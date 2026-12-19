/// @file
/// The shapes of strokes: their caps, joins and dashes.
#include <cmath>
#include <numbers>
#include <vector>

#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Path.hpp"
#include "QiCad/Geometry/StrokeStyle.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::Vector2d;
    using qicad::geo::Angle;
    using qicad::geo::Arc;
    using qicad::geo::BRep2d;
    using qicad::geo::EllipseArc;
    using qicad::geo::Path2d;
    using Style = qicad::geo::StrokeStyle<double>;

    constexpr double pi = std::numbers::pi;

    bool near(double a, double b, double within = 1e-6) {
        return std::abs(a - b) <= within;
    }

    Style styled(Style::Cap cap, Style::Join join, std::vector<double> dashes = {}, double offset = 0.0) {
        Style style;
        style.cap = cap;
        style.join = join;
        style.dashes = std::move(dashes);
        style.dashOffset = offset;
        return style;
    }

    /// From (0, 0) to (10, 0), then up to (10, 10).
    Path2d ell() {
        return Path2d::polyline({Vector2d(0, 0), Vector2d(10, 0), Vector2d(10, 10)});
    }

    Path2d line() {
        return Path2d::polyline({Vector2d(0, 0), Vector2d(10, 0)});
    }

}  // namespace

TEST_CASE("styled strokes: caps") {
    const BRep2d butt = line().stroked(2.0, styled(Style::Cap::butt, Style::Join::mitre));
    CHECK(near(butt.signedArea(), 20.0));
    CHECK((butt.boundingBox().min() == Vector2d(0, -1)));
    CHECK((butt.boundingBox().max() == Vector2d(10, 1)));
    const BRep2d square = line().stroked(2.0, styled(Style::Cap::square, Style::Join::mitre));
    CHECK(near(square.signedArea(), 24.0));
    CHECK((square.boundingBox().min() == Vector2d(-1, -1)));
    const BRep2d round = line().stroked(2.0, styled(Style::Cap::round, Style::Join::bevel));
    CHECK(near(round.signedArea(), 20.0 + pi));
    CHECK(round.loops.size() == 1);
}

TEST_CASE("styled strokes: joins") {
    const auto area = [](Style style) { return ell().stroked(2.0, style).signedArea(); };
    CHECK(near(area(styled(Style::Cap::butt, Style::Join::mitre)), 40.0));
    CHECK(near(area(styled(Style::Cap::butt, Style::Join::bevel)), 39.5));
    CHECK(near(area(styled(Style::Cap::butt, Style::Join::round)), 39.0 + pi / 4));
    // A right angle's mitre is √2 widths long, so a lower limit bevels it.
    Style limited = styled(Style::Cap::butt, Style::Join::mitre);
    limited.mitreLimit = 1.4;
    CHECK(near(area(limited), 39.5));
    limited.mitreLimit = 1.5;
    CHECK(near(area(limited), 40.0));
    // Round ends and corners are the plain stroke.
    const BRep2d round = ell().stroked(2.0, styled(Style::Cap::round, Style::Join::round));
    CHECK(near(round.signedArea(), BRep2d{{BRep2d::Loop{ell().edges}}}.stroked(2.0).signedArea()));
    CHECK(near(ell().stroked(2.0).signedArea(), 40.0 - 1.0 + pi / 4 + pi));
}

TEST_CASE("styled strokes: a closed loop is joined all round") {
    const BRep2d square{
        {BRep2d::Loop{Path2d::polyline({Vector2d(0, 0), Vector2d(10, 0), Vector2d(10, 10), Vector2d(0, 10), Vector2d(0, 0)}).edges}}};
    const BRep2d mitred = square.stroked(2.0, styled(Style::Cap::square, Style::Join::mitre));
    CHECK(near(mitred.signedArea(), 144.0 - 64.0));
    CHECK(mitred.loops.size() == 2);
    CHECK(near(square.stroked(2.0, styled(Style::Cap::butt, Style::Join::bevel)).signedArea(), 80.0 - 2.0));
    // The same run left open has ends, and no corner where they meet.
    const Path2d open{square.loops.front().edges};
    CHECK(near(open.stroked(2.0, styled(Style::Cap::butt, Style::Join::mitre)).signedArea(), 80.0 - 1.0));
}

TEST_CASE("styled strokes: circular arcs are exact") {
    const Arc<double> quarter{Vector2d(0, 0), 5.0, Angle<double>::degrees(0), Angle<double>::degrees(90)};
    const Path2d arc{{quarter}};
    CHECK(near(arc.stroked(2.0, styled(Style::Cap::butt, Style::Join::mitre)).signedArea(), 5.0 * pi));
    CHECK(near(arc.reversed().stroked(2.0, styled(Style::Cap::butt, Style::Join::mitre)).signedArea(), 5.0 * pi));
    CHECK(near(arc.stroked(2.0, styled(Style::Cap::square, Style::Join::mitre)).signedArea(), 5.0 * pi + 4.0));
    // Thicker than its diameter, the line square across it sweeps past the
    // centre too.
    const Path2d tight{{Arc<double>{Vector2d(0, 0), 0.5, Angle<double>::degrees(0), Angle<double>::degrees(90)}}};
    CHECK(near(tight.stroked(2.0, styled(Style::Cap::butt, Style::Join::mitre)).signedArea(), (2.25 + 0.25) * pi / 4));
}

TEST_CASE("styled strokes: dashes") {
    const auto butt = [](std::vector<double> dashes, double offset = 0.0) { return styled(Style::Cap::butt, Style::Join::mitre, std::move(dashes), offset); };
    // [0, 2], [3, 5], [6, 8], [9, 10].
    BRep2d dashed = line().stroked(2.0, butt({2.0, 1.0}));
    CHECK(near(dashed.signedArea(), 14.0));
    CHECK(dashed.loops.size() == 4);
    // An odd count swaps dashes and gaps each time round: [0, 2], [3, 4], [6, 7], [8, 10].
    dashed = line().stroked(2.0, butt({2.0, 1.0, 1.0}));
    CHECK(dashed.loops.size() == 4);
    CHECK(near(dashed.signedArea(), 2.0 * (2.0 + 1.0 + 1.0 + 2.0)));
    // Started one in: [0, 1], [3, 5], [7, 9]; and a negative offset wraps.
    dashed = line().stroked(2.0, butt({2.0, 2.0}, 1.0));
    CHECK(near(dashed.signedArea(), 10.0));
    CHECK(dashed.loops.size() == 3);
    CHECK(near(line().stroked(2.0, butt({2.0, 2.0}, -3.0)).signedArea(), 10.0));
    // A dash across the corner is joined there.
    CHECK(near(ell().stroked(2.0, butt({15.0, 100.0})).signedArea(), 30.0));
    // Square caps on each dash.
    CHECK(near(line().stroked(2.0, styled(Style::Cap::square, Style::Join::mitre, {2.0, 4.0})).signedArea(), 2.0 * (4.0 + 4.0)));
    // Dashes of no length are dots: round, or square along the run.  One
    // that would start just as the run ends isn't drawn: at 0, 2, 4, 6 and 8.
    const BRep2d dots = line().stroked(1.0, styled(Style::Cap::round, Style::Join::round, {0.0, 2.0}));
    CHECK(dots.loops.size() == 5);
    CHECK(near(dots.signedArea(), 5.0 * pi / 4));
    const BRep2d squares = line().stroked(1.0, styled(Style::Cap::square, Style::Join::mitre, {0.0, 3.0}));
    CHECK(squares.loops.size() == 4);
    CHECK(near(squares.signedArea(), 4.0));
    CHECK(line().stroked(1.0, styled(Style::Cap::butt, Style::Join::mitre, {0.0, 3.0})).loops.empty());
    // Round dashes round the corner of a closed loop start again at its start.
    const BRep2d loop{{BRep2d::Loop{Path2d::polyline({Vector2d(0, 0), Vector2d(10, 0), Vector2d(10, 10), Vector2d(0, 0)}).edges}}};
    CHECK(loop.stroked(1.0, styled(Style::Cap::round, Style::Join::round, {4.0, 4.0})).loops.size() >= 4);
}

TEST_CASE("styled strokes: dashes along curves") {
    // A quarter circle 5 round, 5π/2 long, as an ellipse: dashes [0, 1],
    // [2, 3], [4, 5], [6, 7], each an annular piece 0.2 wide.
    const Path2d quarter{{EllipseArc<double>{Vector2d(0, 0), Vector2d(5, 5), Angle<double>::degrees(0), Angle<double>::degrees(0), Angle<double>::degrees(90)}}};
    const Style dashes = styled(Style::Cap::butt, Style::Join::mitre, {1.0, 1.0});
    const BRep2d dashed = quarter.stroked(0.2, dashes);
    CHECK(dashed.loops.size() == 4);
    CHECK(near(dashed.signedArea(), 4.0 * 0.2, 1e-5));
    // The same as a circular arc, exactly.
    const Path2d circular{{Arc<double>{Vector2d(0, 0), 5.0, Angle<double>::degrees(0), Angle<double>::degrees(90)}}};
    CHECK(near(circular.stroked(0.2, dashes).signedArea(), 0.8));
    // Undashed, an elliptical arc's body follows its sides closely.
    CHECK(near(quarter.stroked(2.0, styled(Style::Cap::butt, Style::Join::mitre)).signedArea(), 5.0 * pi, 1e-4));
}

TEST_CASE("styled strokes: Béziers") {
    using Bezier = qicad::geo::Bezier<2, double>;
    // Straight, it is its line: dashed [0, 2], [3, 5], [6, 8], [9, 10].
    const Path2d straight{{Bezier{Vector2d(0, 0), Vector2d(3, 0), Vector2d(6, 0), Vector2d(10, 0)}}};
    const BRep2d dashed = straight.stroked(2.0, styled(Style::Cap::butt, Style::Join::mitre, {2.0, 1.0}));
    CHECK(dashed.loops.size() == 4);
    CHECK(near(dashed.signedArea(), 14.0, 1e-5));
    // Curved, cut square at its ends it is its round stroke less the half
    // circles beyond them.
    const Path2d curve{{Bezier{Vector2d(0, 0), Vector2d(5, 8), Vector2d(10, -8), Vector2d(15, 0)}}};
    const double butt = curve.stroked(1.0, styled(Style::Cap::butt, Style::Join::mitre)).signedArea();
    CHECK(near(butt, curve.stroked(1.0).signedArea() - pi / 4, 1e-4));
    // And dashed with no gaps it is the same again, to within how closely
    // the sides follow the true offsets (each dash's more closely, being
    // followed through as many pieces as the whole curve's).
    CHECK(near(curve.stroked(1.0, styled(Style::Cap::butt, Style::Join::mitre, {1.0, 0.0})).signedArea(), butt, 1e-3));
}
