/// @file
/// The shape molten solder takes.
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <numbers>
#include <vector>

#include "Detail/SolderReflow.hpp"
#include "TestFramework.hpp"

using qicad::Point2d;
namespace reflow = qicad::detail::reflow;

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
    qicad::Vector3d top{0.0, 0.0, 0.0};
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
    const reflow::Joint joint = reflow::fillet(circle(0.85, 200), pin, volume, settings);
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

namespace {

    /// Checks that solder round a pin standing in the middle of a round pad
    /// of `points` points climbs it alike all round.
    void climbsLevel(int points) {
        reflow::Settings settings;
        settings.contactAngle = 30.0 * degrees;
        settings.maxError = 1e-9;
        settings.maxLevels = 4;
        reflow::Wall pin;
        pin.radius = 0.3;
        pin.bottom = 0.0;
        pin.top = 1.5;
        const reflow::Report r = reflow::fillet(circle(0.85, points), pin, 0.12, settings).report;
        CHECK(std::abs(r.wallHigh - r.wallLow) < 1e-6);
    }

}  // namespace

TEST_CASE("Reflowed solder round a pin climbs level, its pad of 84 points") { climbsLevel(84); }

TEST_CASE("Reflowed solder round a pin climbs level, its pad of 120 points") { climbsLevel(120); }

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

// --- joints on any region ------------------------------------------------------------

namespace {

    std::vector<Point2d> reversed(std::vector<Point2d> loop) {
        std::ranges::reverse(loop);
        return loop;
    }

    std::vector<Point2d> rectangle(double x0, double y0, double x1, double y1) { return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}; }

    /// Whether every side of the surface's triangles is met as often one way
    /// as the other (points the same where their coordinates are), so that
    /// it closes.
    bool watertight(const reflow::Surface& surface) {
        std::map<std::tuple<double, double, double>, std::size_t> ids;
        std::vector<std::size_t> id;
        for (const auto& p : surface.points) {
            id.push_back(ids.try_emplace({p.x(), p.y(), p.z()}, ids.size()).first->second);
        }
        std::map<std::pair<std::size_t, std::size_t>, int> sides;
        for (const auto& t : surface.triangles) {
            for (std::size_t k = 0; k < 3; ++k) {
                const std::size_t a = id[t[k]];
                const std::size_t b = id[t[(k + 1) % 3]];
                if (a == b) {
                    return false;
                }
                ++sides[{a, b}];
            }
        }
        return std::ranges::all_of(sides, [&](const auto& side) {
            const auto back = sides.find({side.first.second, side.first.first});
            return back != sides.end() && back->second == side.second;
        });
    }

    /// The volume a closed surface encloses.
    double enclosed(const reflow::Surface& surface) {
        double total = 0.0;
        for (const auto& t : surface.triangles) {
            total += surface.points[t[0]].dot(surface.points[t[1]].cross(surface.points[t[2]])) / 6.0;
        }
        return total;
    }

}  // namespace

TEST_CASE("A joint on a round pad alone is the spherical cap of its volume, closed beneath") {
    reflow::Settings settings;
    settings.maxError = 0.0005;
    const double radius = 0.5;
    const auto pad = circle(radius, 400);
    const double volume = pasteOn(radius);
    const auto joint = reflow::joint({pad}, std::nullopt, volume, settings);
    REQUIRE(joint.has_value());
    const reflow::Report& r = joint->report;
    const double height = reflow::capHeight(radius, volume);
    CHECK(std::abs(r.volume - volume) < 1e-12);
    CHECK(std::abs(r.height - height) < 2.0 * settings.maxError);
    CHECK(watertight(joint->surface));
    CHECK(std::abs(enclosed(joint->surface) - volume) < 1e-9);
}

TEST_CASE("A joint round a pin standing in a ring matches the axisymmetric fillet") {
    reflow::Settings settings;
    settings.contactAngle = 30.0 * degrees;
    settings.maxError = 1e-9;
    settings.maxLevels = 3;
    reflow::Wall pin;
    pin.radius = 0.3;
    pin.bottom = 0.0;
    pin.top = 1.5;
    const double volume = 0.12;
    const auto joint = reflow::joint({circle(0.85, 100), reversed(circle(0.3, 50))}, pin, volume, settings);
    REQUIRE(joint.has_value());
    const auto meridian = reflow::axisymmetricFillet(0.3, 0.85, volume, 30.0 * degrees);
    REQUIRE(meridian.has_value());
    const reflow::Report& r = joint->report;
    CHECK(std::abs(r.volume - volume) < 1e-12);
    CHECK(watertight(joint->surface));
    CHECK(std::abs(enclosed(joint->surface) - volume) < 1e-9);
    // Up the pin as high as the fillet climbs, all round it, at its
    // pressure; meeting the pin at its contact angle, as near as angles
    // measured off the mesh come (first order in its size).
    CHECK(std::abs(r.wallLow - meridian->climb) < 0.002);
    CHECK(std::abs(r.wallHigh - meridian->climb) < 0.002);
    CHECK(std::abs(r.pressure - meridian->pressure) < 0.01 * std::abs(meridian->pressure));
    CHECK(std::abs(r.wallAngleMean - settings.contactAngle) < 4.0 * degrees);
}

TEST_CASE("A joint climbs a chip's termination standing inside its pad") {
    reflow::Settings settings;
    settings.contactAngle = 30.0 * degrees;
    settings.maxError = 0.005;
    reflow::Wall termination;
    termination.profile = rectangle(0.5, -0.4, 0.8, 0.4);
    termination.closed = true;
    termination.bottom = 0.05;
    termination.top = 0.5;
    const auto pad = rectangle(0.425, -0.475, 1.225, 0.475);
    const double volume = 0.8 * 0.95 * 0.12 * 0.51 - 0.3 * 0.8 * 0.05;
    const auto joint = reflow::joint({pad, reversed(termination.profile)}, termination, volume, settings);
    REQUIRE(joint.has_value());
    const reflow::Report& r = joint->report;
    CHECK(std::abs(r.volume - volume) < 1e-12);
    CHECK(watertight(joint->surface));
    CHECK(std::abs(enclosed(joint->surface) - volume) < 1e-9);
    // Up the end face about as high as the prototype's fillet (0.2996 mm),
    // concave, meeting the termination at about its contact angle (to
    // first order in the 5 µm mesh's size).
    CHECK(r.wallHigh > 0.28);
    CHECK(r.wallHigh < 0.33);
    CHECK(r.pressure < 0.0);
    CHECK(std::abs(r.wallAngleMean - settings.contactAngle) < 8.0 * degrees);
}

TEST_CASE("A joint climbs a chip's termination crossing its pad's edge") {
    reflow::Settings settings;
    settings.contactAngle = 30.0 * degrees;
    settings.maxError = 0.005;
    reflow::Wall termination;
    termination.profile = rectangle(0.3, -0.4, 0.8, 0.4);
    termination.closed = true;
    termination.bottom = 0.05;
    termination.top = 0.5;
    const std::vector<Point2d> region{{0.425, -0.475}, {1.225, -0.475}, {1.225, 0.475}, {0.425, 0.475}, {0.425, 0.4}, {0.8, 0.4}, {0.8, -0.4}, {0.425, -0.4}};
    const double volume = 0.8 * 0.95 * 0.12 * 0.51 - 0.375 * 0.8 * 0.05;
    const auto joint = reflow::joint({region}, termination, volume, settings);
    REQUIRE(joint.has_value());
    const reflow::Report& r = joint->report;
    CHECK(std::abs(r.volume - volume) < 1e-12);
    CHECK(watertight(joint->surface));
    CHECK(std::abs(enclosed(joint->surface) - volume) < 1e-9);
    // Pinned at the termination's foot where it leaves the pad, and up its
    // end face as high as when the pad runs round it.
    CHECK(std::abs(r.wallLow - termination.bottom) < 1e-9);
    CHECK(r.wallHigh > 0.28);
    CHECK(r.wallHigh < 0.33);
    CHECK(std::abs(r.wallAngleMean - settings.contactAngle) < 8.0 * degrees);
}

TEST_CASE("A joint on a pad with a hole and a notch holds its volume and closes") {
    reflow::Settings settings;
    settings.maxError = 0.002;
    const std::vector<Point2d> notched{{0.0, 0.0}, {2.0, 0.0}, {2.0, 2.0}, {1.2, 2.0}, {1.2, 0.8}, {0.8, 0.8}, {0.8, 2.0}, {0.0, 2.0}};
    const auto hole = reversed(circle(0.15, 24));
    std::vector<Point2d> via;
    for (const auto& p : hole) {
        via.push_back(Point2d{p.x() + 0.4, p.y() + 0.4});
    }
    const double area = 4.0 - 0.4 * 1.2 - std::numbers::pi * 0.15 * 0.15;
    const double volume = area * 0.12 * 0.51;
    const auto joint = reflow::joint({notched, via}, std::nullopt, volume, settings);
    REQUIRE(joint.has_value());
    CHECK(std::abs(joint->report.volume - volume) < 1e-12);
    CHECK(watertight(joint->surface));
    CHECK(std::abs(enclosed(joint->surface) - volume) < 1e-9);
}

TEST_CASE("A joint with too little solder to climb far lies pressed onto its pad, holding its volume") {
    reflow::Settings settings;
    settings.contactAngle = 30.0 * degrees;
    settings.maxError = 0.005;
    reflow::Wall termination;
    termination.profile = rectangle(0.35, 0.05, 0.75, 0.85);
    termination.closed = true;
    termination.bottom = 0.04;
    termination.top = 0.24;
    const auto pad = rectangle(0.0, 0.0, 0.8, 0.9);
    // A quarter of the paste's volume metal, the film beneath the
    // termination taken from it.
    const double volume = 0.8 * 0.9 * 0.12 * 0.255 - 0.4 * 0.8 * 0.04;
    const auto joint = reflow::joint({pad, reversed(termination.profile)}, termination, volume, settings);
    REQUIRE(joint.has_value());
    CHECK(std::abs(joint->report.volume - volume) < 1e-12);
    CHECK(watertight(joint->surface));
    CHECK(std::abs(enclosed(joint->surface) - volume) < 1e-9);
    for (const auto& p : joint->surface.points) {
        CHECK(p.z() >= -1e-12);
    }
}

namespace {

    /// A joint's pad and wall at a castellation.
    struct Castellation {
        static constexpr double bottom = 0.04;
        static constexpr double land = bottom + 0.035;
        static constexpr double plating = 0.9;
        static constexpr double volume = 0.08;

        reflow::Settings settings;
        reflow::Wall wall;
        std::vector<Point2d> region;
    };

    /// With the notch's half circle in `segments` straight lines, and all of
    /// it turned by `turn` degrees.
    Castellation castellated(int segments = 18, double turn = 0.0) {
        constexpr double bottom = Castellation::bottom;
        constexpr double land = Castellation::land;
        constexpr double plating = Castellation::plating;
        // A module's edge at x = 0, the module beyond it: its land, 0.035 thick,
        // reaching 0.8 along the edge, notched by a half-hole of 0.275 whose
        // plating rises the module's height.  The board's pad runs under it and
        // out past the edge.
        reflow::Settings settings;
        settings.contactAngle = 30.0 * degrees;
        settings.maxError = 0.005;
        constexpr double radius = 0.275;
        std::vector<Point2d> notch;
        for (int k = 0; k <= segments; ++k) {
            const double a = std::numbers::pi * (1.5 - static_cast<double>(k) / segments);
            notch.push_back(Point2d{radius * std::cos(a), radius * std::sin(a)});
        }
        notch.front() = Point2d{0.0, -radius};
        notch.back() = Point2d{0.0, radius};
        reflow::Wall castellation;
        castellation.profile = {{-0.85, -0.4}, {0.0, -0.4}};
        castellation.tops = {land, land};
        for (std::size_t k = 0; k + 1 < notch.size(); ++k) {
            castellation.profile.push_back(notch[k]);
            castellation.tops.push_back(plating);
        }
        castellation.profile.push_back(notch.back());
        castellation.profile.push_back(Point2d{0.0, 0.4});
        castellation.profile.push_back(Point2d{-0.85, 0.4});
        castellation.tops.insert(castellation.tops.end(), {land, land, land});
        castellation.closed = true;
        castellation.bottom = bottom;
        castellation.top = plating;
        // The pad less the land: past the edge, the strips beside the land, and
        // the half-hole.
        std::vector<Point2d> region{{-0.6, -0.45}, {0.5, -0.45}, {0.5, 0.45}, {-0.6, 0.45}, {-0.6, 0.4}, {0.0, 0.4}};
        for (auto p = notch.rbegin(); p != notch.rend(); ++p) {
            region.push_back(*p);
        }
        region.push_back(Point2d{0.0, -0.4});
        region.push_back(Point2d{-0.6, -0.4});
        const double c = std::cos(turn * degrees);
        const double q = std::sin(turn * degrees);
        for (auto* points : {&region, &castellation.profile}) {
            for (Point2d& p : *points) {
                p = Point2d{c * p.x() - q * p.y(), q * p.x() + c * p.y()};
            }
        }
        return {settings, castellation, region};
    }

}  // namespace

TEST_CASE("A joint climbs a castellation's plating past the land beside it") {
    const auto [settings, castellation, region] = castellated();
    constexpr double land = Castellation::land;
    constexpr double plating = Castellation::plating;
    constexpr double volume = Castellation::volume;
    REQUIRE(castellation.tops.size() == castellation.profile.size());
    const auto joint = reflow::joint({region}, castellation, volume, settings);
    REQUIRE(joint.has_value());
    const reflow::Report& r = joint->report;
    CHECK(std::abs(r.volume - volume) < 1e-12);
    CHECK(watertight(joint->surface));
    CHECK(std::abs(enclosed(joint->surface) - volume) < 1e-9);
    // Up the plating, well past the land; on the land's sides, no higher
    // than the land.
    CHECK(r.wallHigh > 0.3);
    CHECK(r.wallHigh <= plating + 1e-9);
    const auto onLandSide = [&](const qicad::Vector3d& p) {
        const Point2d q{p.x(), p.y()};
        const auto near = [&](Point2d a, Point2d b) {
            const qicad::Vector2d d = b - a;
            const double t = std::clamp((q - a).dot(d) / d.dot(d), 0.0, 1.0);
            return (q - (a + d * t)).magnitude() < 1e-7;
        };
        // Not the lips, where the plating rises.
        return (near({-0.6, 0.4}, {0.0, 0.4}) || near({-0.6, -0.4}, {0.0, -0.4}) || near({0.0, 0.29}, {0.0, 0.4}) ||
                near({0.0, -0.4}, {0.0, -0.29}));
    };
    for (const auto& p : joint->surface.points) {
        if (onLandSide(p)) {
            CHECK(p.z() <= land + 1e-9);
        }
    }
}

namespace {

    /// Checks that the joint is closed and holds its volume with the notch
    /// in `segments` lines, turned by `turn` degrees.  A case for each, so
    /// that none takes long.
    void closesAtCastellation(int segments, double turn = 0.0) {
        const auto [settings, castellation, region] = castellated(segments, turn);
        const auto joint = reflow::joint({region}, castellation, Castellation::volume, settings);
        REQUIRE(joint.has_value());
        CHECK(watertight(joint->surface));
        CHECK(std::abs(enclosed(joint->surface) - Castellation::volume) < 1e-9);
    }

}  // namespace

TEST_CASE("A joint at a castellation is watertight, its notch in 7 lines") { closesAtCastellation(7); }

TEST_CASE("A joint at a castellation is watertight, its notch in 10 lines") { closesAtCastellation(10); }

TEST_CASE("A joint at a castellation is watertight, its notch in 12 lines") { closesAtCastellation(12); }

TEST_CASE("A joint at a castellation is watertight, its notch in 13 lines") { closesAtCastellation(13); }

TEST_CASE("A joint at a castellation is watertight, its notch in 15 lines") { closesAtCastellation(15); }

TEST_CASE("A joint at a castellation is watertight, its notch in 22 lines") { closesAtCastellation(22); }

TEST_CASE("A joint at a castellation is watertight, its notch in 23 lines") { closesAtCastellation(23); }

// A few degrees off an axis.
TEST_CASE("A joint at a castellation is watertight, its notch in 18 lines, turned 1 degrees") { closesAtCastellation(18, 1.0); }

TEST_CASE("A joint at a castellation is watertight, its notch in 24 lines, turned 1 degrees") { closesAtCastellation(24, 1.0); }

TEST_CASE("A joint at a castellation is watertight, its notch in 9 lines, turned 7 degrees") { closesAtCastellation(9, 7.0); }

TEST_CASE("A joint at a castellation is watertight, its notch in 14 lines, turned 93 degrees") { closesAtCastellation(14, 93.0); }

TEST_CASE("A joint at a castellation is watertight, its notch in 18 lines, turned 93 degrees") { closesAtCastellation(18, 93.0); }

TEST_CASE("A joint at a castellation is watertight, its notch in 7 lines, turned 184 degrees") { closesAtCastellation(7, 184.0); }

TEST_CASE("A joint at a castellation is watertight, its notch in 20 lines, turned 271 degrees") { closesAtCastellation(20, 271.0); }

TEST_CASE("A joint at a castellation is watertight, its notch in 13 lines, turned 354 degrees") { closesAtCastellation(13, 354.0); }

TEST_CASE("A joint at a castellation is watertight, its notch in 24 lines, turned 185 degrees") { closesAtCastellation(24, 185.0); }

TEST_CASE("A joint at a castellation is watertight, its notch in 15 lines, turned 260 degrees") { closesAtCastellation(15, 260.0); }

TEST_CASE("A joint at a castellation is watertight, its notch in 24 lines, turned 260 degrees") { closesAtCastellation(24, 260.0); }

TEST_CASE("A joint at a castellation is watertight, its notch in 7 lines, turned 300 degrees") { closesAtCastellation(7, 300.0); }

TEST_CASE("A joint at a castellation plated only as high as its land climbs no further") {
    const auto [settings, castellation, region] = castellated();
    constexpr double land = Castellation::land;
    reflow::Wall flat = castellation;
    flat.tops.clear();
    flat.top = land;
    const auto low = reflow::joint({region}, flat, Castellation::volume, settings);
    REQUIRE(low.has_value());
    CHECK(low->report.wallHigh <= land + 1e-9);
}

TEST_CASE("A joint climbs a termination along two stretches, an open via's hole between them") {
    // The chip's termination crossing its pad's edge, the pad bitten beside
    // its end face (a via's hole breaking into it): the solder meets the
    // face either side of the bite, pinned to the pad round the bite.
    reflow::Settings settings;
    settings.contactAngle = 30.0 * degrees;
    settings.maxError = 0.005;
    reflow::Wall termination;
    termination.profile = rectangle(0.3, -0.4, 0.8, 0.4);
    termination.closed = true;
    termination.bottom = 0.05;
    termination.top = 0.5;
    const std::vector<Point2d> region{{0.425, -0.475}, {1.225, -0.475}, {1.225, 0.475}, {0.425, 0.475}, {0.425, 0.4}, {0.8, 0.4},
                                      {0.8, 0.1},      {0.85, 0.1},     {0.85, -0.1},    {0.8, -0.1},     {0.8, -0.4},  {0.425, -0.4}};
    const double volume = (0.8 * 0.95 - 0.05 * 0.2) * 0.12 * 0.51 - 0.375 * 0.8 * 0.05;
    const auto joint = reflow::joint({region}, termination, volume, settings);
    REQUIRE(joint.has_value());
    const reflow::Report& r = joint->report;
    CHECK(std::abs(r.volume - volume) < 1e-12);
    CHECK(watertight(joint->surface));
    CHECK(std::abs(enclosed(joint->surface) - volume) < 1e-9);
    // Pinned at the face's foot either side of the bite, and up it beyond
    // as high as with no bite (0.28 to 0.33), a little less so near.
    CHECK(std::abs(r.wallLow - termination.bottom) < 1e-9);
    CHECK(r.wallHigh > 0.25);
    CHECK(r.wallHigh < 0.33);
    // The same either side of the bite, as the pad and termination are.
    double above = 0.0;
    double below = 0.0;
    for (const auto& p : joint->surface.points) {
        if (std::abs(p.x() - 0.8) < 1e-9) {
            (p.y() > 0.0 ? above : below) = std::max(p.y() > 0.0 ? above : below, p.z());
        }
    }
    CHECK(above > 0.25);
    CHECK(std::abs(above - below) < 0.01);
}

TEST_CASE("A joint takes no notice of a slit of no width in its region") {
    // A termination as wide as its pad, its sides on the pad's edges: cut
    // from the pad, the region left can run out along one of them and back.
    reflow::Settings settings;
    settings.contactAngle = 30.0 * degrees;
    settings.maxError = 0.005;
    reflow::Wall termination;
    termination.profile = rectangle(0.3, -0.4, 0.8, 0.4);
    termination.closed = true;
    termination.bottom = 0.05;
    termination.top = 0.5;
    // The same loop, but for the slit out from (0.8, -0.4) to (0.6, -0.4).
    const std::vector<Point2d> clean{{1.225, -0.4}, {1.225, 0.4}, {0.8, 0.4}, {0.8, -0.4}};
    const std::vector<Point2d> slit{{1.225, -0.4}, {1.225, 0.4}, {0.8, 0.4}, {0.8, -0.4}, {0.6, -0.4}};
    const double volume = 0.425 * 0.8 * 0.12 * 0.51;
    const auto expected = reflow::joint({clean}, termination, volume, settings);
    const auto joint = reflow::joint({slit}, termination, volume, settings);
    REQUIRE(expected.has_value());
    REQUIRE(joint.has_value());
    CHECK(watertight(joint->surface));
    CHECK(std::abs(enclosed(joint->surface) - volume) < 1e-9);
    CHECK(joint->surface.points.size() == expected->surface.points.size());
    CHECK(std::abs(joint->report.wallHigh - expected->report.wallHigh) < 1e-12);
    CHECK(std::abs(joint->report.pressure - expected->report.pressure) < 1e-9);
}

TEST_CASE("A joint climbs two leads standing on one pad, each from its own gap") {
    // Two lands of a module standing on one pad, the solder round both: the
    // same either side when they stand alike, and up each from its own gap.
    reflow::Settings settings;
    settings.contactAngle = 30.0 * degrees;
    settings.maxError = 0.005;
    reflow::Wall left;
    left.profile = rectangle(0.3, 0.3, 0.7, 0.7);
    left.closed = true;
    left.bottom = 0.05;
    left.top = 0.4;
    reflow::Wall right = left;
    right.profile = rectangle(1.3, 0.3, 1.7, 0.7);
    const std::vector<Point2d> pad = rectangle(0.0, 0.0, 2.0, 1.0);
    const double volume = (2.0 - 2.0 * 0.16) * 0.06;
    const auto alike = reflow::joint({pad, reversed(left.profile), reversed(right.profile)}, std::vector<reflow::Wall>{left, right}, volume, settings);
    REQUIRE(alike.has_value());
    CHECK(std::abs(alike->report.volume - volume) < 1e-12);
    CHECK(watertight(alike->surface));
    CHECK(std::abs(enclosed(alike->surface) - volume) < 1e-9);
    const auto highest = [](const reflow::Surface& surface, double x0, double x1) {
        double high = 0.0;
        for (const auto& p : surface.points) {
            if (p.x() > x0 && p.x() < x1) {
                high = std::max(high, p.z());
            }
        }
        return high;
    };
    CHECK(highest(alike->surface, 0.0, 1.0) > 0.1);
    CHECK(std::abs(highest(alike->surface, 0.0, 1.0) - highest(alike->surface, 1.0, 2.0)) < 0.005);
    // The right one higher off the pad: its wall's foot, and the solder's
    // edge there, no lower than its gap.
    reflow::Wall raised = right;
    raised.bottom = 0.08;
    const auto apart = reflow::joint({pad, reversed(left.profile), reversed(raised.profile)}, std::vector<reflow::Wall>{left, raised}, volume, settings);
    REQUIRE(apart.has_value());
    CHECK(std::abs(apart->report.volume - volume) < 1e-12);
    CHECK(watertight(apart->surface));
    CHECK(std::abs(enclosed(apart->surface) - volume) < 1e-9);
    double lowestOnRaised = 1.0;
    for (const auto& p : apart->surface.points) {
        if (p.x() > 1.3 - 1e-9 && p.x() < 1.7 + 1e-9 && p.y() > 0.3 - 1e-9 && p.y() < 0.7 + 1e-9 && p.z() > 0.0) {
            lowestOnRaised = std::min(lowestOnRaised, p.z());
        }
    }
    CHECK(lowestOnRaised >= 0.08 - 1e-9);
}

TEST_CASE("A pad's pieces either side of a lead settle at one pressure") {
    // A lead across a pad 2 by 1, leaving a strip 0.05 wide at one end and
    // a piece 0.8 wide at the other: the solder of both one liquid, joined
    // through the film beneath the lead.  Each piece holds what it would
    // alone at the joint's pressure, not a share by area.
    reflow::Settings settings;
    settings.contactAngle = 30.0 * degrees;
    settings.maxError = 0.005;
    reflow::Wall lead;
    lead.profile = rectangle(0.05, -0.2, 1.2, 1.2);
    lead.closed = true;
    lead.bottom = 0.04;
    lead.top = 0.3;
    const std::vector<Point2d> strip = rectangle(0.0, 0.0, 0.05, 1.0);
    const std::vector<Point2d> wide = rectangle(1.2, 0.0, 2.0, 1.0);
    const double volume = 0.1;
    const auto joined = reflow::joint({strip, wide}, std::vector<reflow::Wall>{lead}, volume, settings);
    REQUIRE(joined.has_value());
    CHECK(std::abs(joined->report.volume - volume) < 1e-12);
    CHECK(watertight(joined->surface));
    CHECK(std::abs(enclosed(joined->surface) - volume) < 1e-9);
    // What each piece holds: the volume its own closed surface encloses (all
    // of the strip's at x ≤ 0.05, all of the other's at x ≥ 1.2).
    const auto held = [&](bool inStrip) {
        double total = 0.0;
        for (const auto& t : joined->surface.triangles) {
            const auto& points = joined->surface.points;
            if ((points[t[0]].x() + points[t[1]].x() + points[t[2]].x() < 1.8) == inStrip) {
                total += points[t[0]].dot(points[t[1]].cross(points[t[2]])) / 6.0;
            }
        }
        return total;
    };
    const double inStrip = held(true);
    const double inWide = held(false);
    CHECK(std::abs(inStrip + inWide - volume) < 1e-9);
    double highest = 0.0;
    for (const auto& p : joined->surface.points) {
        if (p.x() < 0.6) {
            highest = std::max(highest, p.z());
        }
    }
    // The strip's surface all but flat from its pinned edge to the lead,
    // holding far less than its share by area (which would bulge it into a
    // ridge), and no higher than the lead.
    CHECK(inStrip < 0.5 * volume * 0.05 / 0.85);
    CHECK(highest < lead.top);
    // The wide piece alone with what it holds: the joint's pressure.  (Not
    // the strip: its shape set by its pinned edge and its angle at the
    // lead, what it holds barely changes with the pressure, so the pressure
    // follows it too sharply to compare.)
    const auto wideAlone = reflow::joint({wide}, std::vector<reflow::Wall>{lead}, inWide, settings);
    REQUIRE(wideAlone.has_value());
    CHECK(std::abs(wideAlone->report.pressure - joined->report.pressure) < 0.02 * joined->report.pressure);
}
