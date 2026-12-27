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

TEST_CASE("track routing: there is as much room by what is near as by all there is") {
    std::vector<TrackObstacle> obstacles;
    for (int i = 0; i < 60; ++i) {
        obstacles.push_back(rectangle({i % 10 * 3.0, i / 10 * 3.0}, {i % 10 * 3.0 + 1, i / 10 * 3.0 + 1.5}, 0.2));
    }
    obstacles.push_back({{{{0, 0}, {30, 18}}}, 0.3, true});
    const TrackField field({rectangle({10.5, 7}, {11, 8}, 0.1)}, std::make_shared<const TrackField>(obstacles));
    // Slanting too, and wholly inside one of them.
    TrackNearby near;
    for (const std::vector<Point2d>& round :
         {std::vector<Point2d>{{9, 6}, {14, 6}, {9, 10}, {14, 10}}, std::vector<Point2d>{{12, 3}, {15, 6}, {9, 6}, {12, 9}},
          std::vector<Point2d>{{12.4, 6.6}, {12.6, 6.9}}}) {
        near.gather({&field}, round, 0.15);
        bool isSame = true;
        for (const Point2d& a : round) {
            for (const Point2d& b : round) {
                for (double along = 0; along <= 1; along += 0.05) {
                    const Point2d at = a + (b - a) * along;
                    isSame = isSame && near.hasRoom(at) == (field.room(at, 0.15) >= 0.15 - 1e-6) && near.isClear(a, at) == field.isClear(a, at, 0.15);
                }
            }
        }
        CHECK(isSame);
    }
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

TEST_CASE("track routing: a track that has to arrive is known to be shut in without looking for it") {
    const auto wallWith = [](double gap) {
        return TrackField({rectangle({4, -100}, {6, 0}, 0.2), rectangle({4, gap}, {6, 100}, 0.2)});
    };
    TrackRequest request = straightAcross();
    request.isAllOrNothing = true;
    CHECK(isShutIn(wallWith(0), request));
    CHECK(!routeTrack(wallWith(0), request).arrives);
    // There is just room for it and what it keeps clear by.
    CHECK(!isShutIn(wallWith(0.7), request));
    CHECK(routeTrack(wallWith(0.7), request).arrives);
    // Nor is there a way to where there isn't room.
    CHECK(isShutIn(TrackField({rectangle({9, -1}, {11, 1}, 0.2)}), request));
    CHECK(!isShutIn(TrackField({}), request));
}

TEST_CASE("track routing: what is kept of how far it is round a field is as it is without") {
    const auto base = std::make_shared<const TrackField>(std::vector<TrackObstacle>{rectangle({4, -3}, {6, 5}, 0.2)});
    const TrackField more({rectangle({1, -6}, {3, -2}, 0.2), {{{{8, -5}, {8, 5}}}, 0.3, true}}, base);
    const TrackSurvey survey(base);
    const Point2d to(10, 0), low(-10, -10), high(20, 10);
    for (const bool isSquare : {false, true}) {
        // Asked for again, it is the same.
        CHECK(survey.distances(to, 0.1, low, high, isSquare) == survey.distances(to, 0.1, low, high, isSquare));
        const TrackDistances plain(*base, to, 0.1, low, high, isSquare);
        const auto kept = survey.distances(to, 0.1, low, high, isSquare);
        for (const bool isExact : {false, true}) {
            const TrackDistances all(more, to, 0.1, low, high, isSquare, isExact), again = survey.distances(more, to, 0.1, low, high, isSquare, isExact);
            bool isSame = true;
            for (double x = -10; x < 20; x += 0.37) {
                for (double y = -10; y < 10; y += 0.37) {
                    isSame = isSame && plain.from({x, y}) == kept->from({x, y}) && all.from({x, y}) == again.from({x, y});
                }
            }
            CHECK(isSame);
            CHECK(all.from({0, 0}) > plain.from({0, 0}));
        }
    }
}

TEST_CASE("track routing: a long way round what is there is found by how far it is") {
    for (const bool isQuick : {false, true}) {
        // Past the ends of a row of walls, up and down in turn: more of them than a quick look finds a way by, for one that isn't.
        const int count = isQuick ? 5 : 6;
        std::vector<TrackObstacle> walls;
        for (int i = 0; i < count; ++i) {
            walls.push_back(rectangle({2.0 + i * 3, i % 2 ? -8.0 : -40.0}, {2.5 + i * 3, i % 2 ? 40.0 : 8.0}, 0.2));
        }
        const TrackField field(walls);
        TrackRequest request = straightAcross();
        request.end = {3.0 + count * 3, 0};
        request.guide.clear();
        const TrackDistances distances(field, request.end, request.half, {-20, -20}, {40, 20}, false);
        request.distances = &distances;
        request.isQuick = isQuick;
        request.isAllOrNothing = true;
        const TrackRoute route = routeTrack(field, request);
        REQUIRE(route.arrives);
        CHECK(isClear(field, route.points, 0.1));
    }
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
