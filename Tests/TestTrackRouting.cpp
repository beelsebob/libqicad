/// @file
/// Finding ways for tracks round what is there, and making the wires of a bus as long as each other.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Routing/TrackBus.hpp"
#include "QiCad/Routing/TrackRouting.hpp"
#include "TestFramework.hpp"

using qicad::Point2d;
using namespace qicad::routing;

namespace {

    TrackObstacle rectangle(const Point2d& low, const Point2d& high, double clearance) {
        const Point2d right(high.x(), low.y()), left(low.x(), high.y());
        return {{{low, right}, {right, high}, {high, left}, {left, low}}, clearance};
    }

    bool isClear(const TrackField& field, const std::vector<Point2d>& points, double half) {
        for (std::size_t i = 1; i < points.size(); ++i) {
            if (!field.isClear(points[i - 1], points[i], half - 1e-5)) {
                return false;
            }
        }
        return true;
    }

    TrackRequest straightAcross() {
        return {.start = {0, 0}, .end = {10, 0}, .half = 0.1, .heading = {}, .guide = {{0, 0}, {10, 0}}, .previous = {}};
    }

}  // namespace

TEST_CASE("track routing: there is as much room as what is in the way leaves") {
    // Many, so that they are found by where they are.
    std::vector<TrackObstacle> obstacles;
    for (int i = 0; i < 100; ++i) {
        obstacles.push_back(rectangle({i * 2.0, 0}, {i * 2.0 + 1, 1}, 0.2));
    }
    const TrackField field(obstacles);
    CHECK(std::abs(field.room({50.5, 3}, 10) - 1.8) < 1e-9);
    CHECK(std::abs(field.room({50.5, 3}, 1) - 1) < 1e-9);
    CHECK(field.room({50.5, 0.5}, 10) < 0);
    CHECK(field.isClear({0, 3}, {200, 3}, 1.7));
    CHECK(!field.isClear({0, 3}, {200, 3}, 1.9));

    // One made with another has all that is in that too.
    const TrackField more({rectangle({50, 4}, {51, 5}, 0.2)}, std::make_shared<const TrackField>(obstacles));
    CHECK(std::abs(more.room({50.5, 3}, 10) - 0.8) < 1e-9);
    CHECK(more.room({50.5, 0.5}, 10) < 0);
}

TEST_CASE("track routing: a track goes straight where it can, and else round") {
    const TrackRoute straight = routeTrack(TrackField({}), straightAcross());
    CHECK(straight.arrives);
    CHECK(straight.points.size() == 2);

    const TrackField field({rectangle({4, -1}, {6, 1}, 0.2)});
    for (const bool isSquare : {false, true}) {
        TrackRequest request = straightAcross();
        request.isSquare = isSquare;
        const TrackRoute round = routeTrack(field, request);
        REQUIRE(round.arrives);
        CHECK(round.points.size() > 2);
        CHECK(isClear(field, round.points, 0.1));
        for (std::size_t i = 1; i < round.points.size(); ++i) {
            const auto along = round.points[i] - round.points[i - 1];
            const double x = std::abs(along.x()), y = std::abs(along.y());
            CHECK((std::min(x, y) < 1e-6 || (!isSquare && std::abs(x - y) < 1e-6)));
        }
    }
}

TEST_CASE("track routing: a track shut in goes as near as it can") {
    const TrackField field({rectangle({4, -100}, {6, 100}, 0.2)});
    const TrackRoute route = routeTrack(field, straightAcross());
    CHECK(!route.arrives);
    REQUIRE(!route.points.empty());
    CHECK(isClear(field, route.points, 0.1));
}

TEST_CASE("track routing: the nets of a bus differ in one number") {
    const std::vector<std::string> all{"Data0", "Data1", "Data2", "Clock", "GND"};
    CHECK((busNets("Data1", all) == std::vector<std::string>{"Data0", "Data1", "Data2"}));
    CHECK((busNets("Clock", all) == std::vector<std::string>{"Clock"}));
}

TEST_CASE("track routing: the wires of a bus are made as long as each other, and straight again") {
    const std::vector<double> half(2, 0.1);
    const std::vector<std::vector<double>> apart(2, std::vector<double>(2, 0.2));
    const std::vector<CornerPath> plain{{{{0, 0}, {40, 0}}, {0, 0}}, {{{0, 5}, {45, 5}}, {0, 0}}};
    const auto open = std::make_shared<const TrackField>(std::vector<TrackObstacle>());
    const std::vector<char> forwards(2, 0);
    const MeanderShape shape;

    std::vector<CornerPath> wires = plain;
    REQUIRE(balance(wires, half, apart, 0.1, shape, forwards, forwards, {open, open}, *open, false));
    CHECK(std::abs(lengthOf(wires[0]) - lengthOf(wires[1])) < 0.1 + 1e-6);
    CHECK(std::abs(lengthOf(wires[1]) - 45) < 1e-6);
    CHECK(leastGap(wires, half) > 0.2 - 1e-6);
    CHECK(straighten(wires[0], half[0], shape.least));
    CHECK(std::abs(lengthOf(wires[0]) - 40) < 1e-6);

    // Hemmed in, they stay as they were.
    const auto shut =
        std::make_shared<const TrackField>(std::vector<TrackObstacle>{rectangle({-5, 0.35}, {50, 4.65}, 0.2), rectangle({-5, -5}, {50, -0.35}, 0.2)});
    wires = plain;
    CHECK(!balance(wires, half, apart, 0.1, shape, forwards, forwards, {shut, shut}, *shut, false));
    CHECK(wires[0].points == plain[0].points);

    // So do they when it is no longer wanted.
    CHECK(!balance(wires, half, apart, 0.1, shape, forwards, forwards, {open, open}, *open, false, [] { return true; }));
    CHECK(wires[0].points == plain[0].points);
}
