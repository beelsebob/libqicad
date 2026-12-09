#include <cmath>
#include <numbers>
#include <vector>

#include "Detail/SolderReflow.hpp"
#include "TestFramework.hpp"

using kicad::Point2d;
namespace reflow = kicad::detail::reflow;

namespace {

    constexpr double degrees = std::numbers::pi / 180.0;

    std::vector<Point2d> circle(double radius, int sides) {
        std::vector<Point2d> out;
        for (int k = 0; k < sides; ++k) {
            const double a = 2.0 * std::numbers::pi * k / sides;
            out.push_back(Point2d{radius * std::cos(a), radius * std::sin(a)});
        }
        return out;
    }

    /// Paste printed to a round pad's outline, 0.12 mm thick, half metal.
    double pasteOn(double radius) { return std::numbers::pi * radius * radius * 0.12 * 0.5; }

}  // namespace

// --- a lone pad ------------------------------------------------------------------

TEST_CASE("Reflowed solder on a round pad is the spherical cap of its volume") {
    reflow::Settings settings;
    settings.maxError = 0.0005;
    const double radius = 0.5;
    const double volume = pasteOn(radius);
    const reflow::Joint joint = reflow::dome(circle(radius, 2000), volume, settings);
    const reflow::Report& r = joint.report;
    // The volume is held exactly; the shape to the tolerance asked for.
    CHECK(std::abs(r.volume - volume) < 1e-12);
    const double height = reflow::capHeight(radius, volume);
    const double sphere = (radius * radius + height * height) / (2.0 * height);
    CHECK(std::abs(r.height - height) < 2.0 * settings.maxError);
    CHECK(std::abs(r.pressure - 2.0 / sphere) < 0.01 * 2.0 / sphere);
    // It meets the pad's edge at the cap's angle all round.
    const double angle = 2.0 * std::atan(height / radius);
    CHECK(std::abs(r.padAngleMean - angle) < 0.5 * degrees);
    CHECK(r.padAngleHigh - r.padAngleLow < 0.5 * degrees);
    CHECK(r.sagitta <= settings.maxError);
    CHECK(r.residual < 1e-3);
}

TEST_CASE("Reflowed solder on a round pad comes closer to the cap as the mesh is refined") {
    const double radius = 0.5;
    const double volume = pasteOn(radius);
    const double height = reflow::capHeight(radius, volume);
    double previous = 1.0;
    for (const int levels : {2, 3, 4}) {
        reflow::Settings settings;
        settings.maxError = 1e-9;
        settings.maxLevels = levels;
        const double error = std::abs(reflow::dome(circle(radius, 2000), volume, settings).report.height - height);
        // About a quarter each time: second order in the edges' length.
        CHECK(error < previous / 3.0);
        previous = error;
    }
}

TEST_CASE("Reflowed solder on a rectangular pad holds its volume and meets the edge flatter at the corners") {
    reflow::Settings settings;
    settings.maxError = 0.001;
    const std::vector<Point2d> pad{{-0.4, -0.25}, {0.4, -0.25}, {0.4, 0.25}, {-0.4, 0.25}};
    const double volume = 0.8 * 0.5 * 0.12 * 0.5;
    const reflow::Joint joint = reflow::dome(pad, volume, settings);
    const reflow::Report& r = joint.report;
    CHECK(std::abs(r.volume - volume) < 1e-12);
    // Steepest across the narrow side's middle, flattest into the corners.
    CHECK(r.padAngleHigh > r.padAngleMean + 5.0 * degrees);
    CHECK(r.padAngleLow < r.padAngleMean - 5.0 * degrees);
    CHECK(r.pressure > 0.0);
    // Highest in the middle.
    kicad::Vector3d top{0.0, 0.0, 0.0};
    for (const auto& p : joint.surface.points) {
        if (p.z() > top.z()) {
            top = p;
        }
    }
    CHECK(std::abs(top.x()) < 0.05);
    CHECK(std::abs(top.y()) < 0.05);
}

TEST_CASE("Gravity flattens a large pad's solder and lets it hang taller upside down") {
    const double radius = 2.5;
    const double volume = pasteOn(radius);
    reflow::Settings settings;
    settings.maxError = 0.001;
    settings.maxLevels = 4;
    const double free = reflow::dome(circle(radius, 2000), volume, settings).report.height;
    settings.capillaryLength = 2.56;
    const double sitting = reflow::dome(circle(radius, 2000), volume, settings).report.height;
    settings.hanging = true;
    const double hanging = reflow::dome(circle(radius, 2000), volume, settings).report.height;
    CHECK(sitting < free * 0.99);
    CHECK(hanging > free * 1.01);
}

// --- joints ------------------------------------------------------------------------

TEST_CASE("Reflowed solder round a pin matches the axisymmetric Young-Laplace fillet") {
    reflow::Settings settings;
    settings.contactAngle = 30.0 * degrees;
    settings.maxError = 1e-9;
    settings.maxLevels = 4;
    reflow::Wall pin;
    pin.radius = 0.3;
    pin.bottom = 0.0;
    pin.top = 1.5;
    const double volume = 0.12;
    const reflow::Joint joint = reflow::fillet(circle(0.85, 4000), pin, volume, settings);
    const auto meridian = reflow::axisymmetricFillet(0.3, 0.85, volume, 30.0 * degrees);
    REQUIRE(meridian.has_value());
    const reflow::Report& r = joint.report;
    CHECK(std::abs(r.volume - volume) < 1e-12);
    CHECK(std::abs(r.wallHigh - meridian->climb) < 0.002 * meridian->climb);
    CHECK(std::abs(r.wallHigh - r.wallLow) < 1e-6);
    CHECK(std::abs(r.pressure - meridian->pressure) < 0.002 * std::abs(meridian->pressure));
    // The angles, measured off the triangles at the edge, to first order.
    CHECK(std::abs(r.wallAngleMean - 30.0 * degrees) < 1.5 * degrees);
    CHECK(std::abs(r.padAngleMean - meridian->ringAngle) < 0.5 * degrees);
}

TEST_CASE("Reflowed solder climbs a chip resistor's termination at its contact angle") {
    // An 0603: terminations 0.3 mm long, 0.8 mm wide, 0.45 mm high, 0.05 mm
    // off the pad; the pad 0.75 × 0.95 mm from the terminations' inner edges.
    reflow::Settings settings;
    settings.contactAngle = 30.0 * degrees;
    settings.maxError = 1e-9;
    settings.maxLevels = 3;
    reflow::Wall termination;
    termination.profile = {{0.5, -0.4}, {0.8, -0.4}, {0.8, 0.4}, {0.5, 0.4}};
    termination.bottom = 0.05;
    termination.top = 0.5;
    const std::vector<Point2d> pad{{0.5, -0.475}, {1.25, -0.475}, {1.25, 0.475}, {0.5, 0.475}};
    const double volume = 0.75 * 0.95 * 0.12 * 0.5 - 0.3 * 0.8 * 0.05;
    const reflow::Joint joint = reflow::fillet(pad, termination, volume, settings);
    const reflow::Report& r = joint.report;
    CHECK(std::abs(r.volume - volume) < 1e-12);
    // A concave fillet partway up the end face.
    CHECK(r.pressure < 0.0);
    CHECK(r.wallHigh > termination.bottom + 0.15);
    CHECK(r.wallHigh < termination.top - 0.1);
    CHECK(std::abs(r.wallAngleMean - 30.0 * degrees) < 5.0 * degrees);
    // Symmetric about the termination's middle.
    double low = 0.0;
    double high = 0.0;
    for (const auto& p : joint.surface.points) {
        if (std::abs(p.x() - 0.8) < 1e-9 && std::abs(std::abs(p.y()) - 0.4) < 1e-9) {
            (p.y() < 0.0 ? low : high) = p.z();
        }
    }
    CHECK(low > termination.bottom);
    CHECK(std::abs(low - high) < 1e-3);
}

TEST_CASE("A Young-Laplace fillet holds the volume asked for") {
    const auto meridian = reflow::axisymmetricFillet(0.3, 0.85, 0.12, 30.0 * degrees);
    REQUIRE(meridian.has_value());
    double volume = 0.0;
    for (std::size_t k = 0; k + 1 < meridian->points.size(); ++k) {
        const Point2d& a = meridian->points[k];
        const Point2d& b = meridian->points[k + 1];
        volume += std::numbers::pi * (b.x() * b.x() - a.x() * a.x()) * (a.y() + b.y()) / 2.0;
    }
    CHECK(std::abs(volume - 0.12) < 1e-4);
    CHECK(std::abs(meridian->points.front().y() - meridian->climb) < 1e-12);
    CHECK(std::abs(meridian->points.back().y()) < 1e-12);
}
