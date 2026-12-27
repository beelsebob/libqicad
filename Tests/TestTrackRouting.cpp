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

TEST_CASE("track routing: ways are as unlike as what only one of them does is long") {
    const std::vector<Point2d> up{{0, 0}, {4, 4}, {20, 4}};
    // The same shape beside it, turning elsewhere, is much alike; along first, and then up, isn't.
    CHECK(unlikeness(up, up) < 1e-9);
    CHECK(unlikeness(up, {{0, -0.4}, {4.2, 3.6}, {20, 3.6}}) < 1);
    CHECK(unlikeness(up, {{0, -0.4}, {16, -0.4}, {20, 3.6}}) > 3);
}

TEST_CASE("track routing: a wire goes as the one beside it does, if there is a way that does") {
    const std::vector<Point2d> beside{{0, 0}, {6, 6}, {30, 6}};
    const TrackRequest request{
        .start = {0, -0.5},
        .end = {30, 5.5},
        .half = 0.1,
        .heading = {},
        .guide = {},
        .tolerance = 0.5,
        .previous = {},
        .isQuick = true,
        .isAllOrNothing = true};
    const std::vector<Point2d> like = likeOthers(TrackField({trackObstacle(beside, 0.1, 0.1)}), request, {beside}, true);
    CHECK(like.size() == 3 && unlikeness(like, beside) < 1);
    // Else as it can, unless only that will do; and not at all where it is shut in.
    const TrackField wall({rectangle({4, -1}, {5, 20}, 0.1), trackObstacle(beside, 0.1, 0.1)});
    CHECK(!likeOthers(wall, request, {beside}, true).empty());
    const TrackField box({rectangle({-1, -1.4}, {1, 0.6}, 0.1)});
    CHECK(likeOthers(box, request, {beside}, true).empty());
}

TEST_CASE("track routing: the wires of a bus step aside for what is in their way, and straight back") {
    const std::size_t count = 5;
    const std::vector<double> half(count, 0.1);
    const std::vector<std::vector<double>> apart(count, std::vector<double>(count, 0.2));
    const std::vector<std::size_t> order{0, 1, 2, 3, 4};
    const auto straight = [&] {
        std::vector<CornerPath> wires;
        for (std::size_t i = 0; i < count; ++i) {
            wires.push_back({{{0, static_cast<double>(i) * 0.4}, {20, static_cast<double>(i) * 0.4}}, {0, 0}});
        }
        return wires;
    };
    // A via a little above the middle one.
    const auto field = std::make_shared<const TrackField>(std::vector<TrackObstacle>{{{{{10, 0.85}, {10, 0.85}}}, 0.5, true}});
    const std::vector<std::shared_ptr<const TrackField>> fields(count, field);
    for (const bool isSquare : {false, true}) {
        std::vector<CornerPath> wires = straight();
        std::vector<std::vector<char>> wanted(count, std::vector<char>(2, 0));
        REQUIRE(wobble(wires, wanted, half, apart, order, fields, isSquare, false));
        CHECK(leastGap(wires, half) > 0.2 - 1e-3);
        for (std::size_t i = 0; i < count; ++i) {
            CHECK(isClear(*field, wires[i].flattened(0.001), 0.1 - 1e-3));
            // All of them are in their own lanes but for near it.
            const double lane = static_cast<double>(i) * 0.4;
            for (const Point2d& point : wires[i].points) {
                CHECK(std::abs(point.y() - lane) < 1e-6 || std::abs(point.x() - 10) < 4);
            }
            CHECK(lengthOf(wires[i]) < 20 + 2.5);
        }
        // Those above it go over, and the rest under.
        CHECK(wires[2].points.size() > 2);
        CHECK(wires[3].points.size() > 2);
    }

    // With nothing in the way they stay as they are, and where it is right across there is no way.
    std::vector<CornerPath> wires = straight();
    std::vector<std::vector<char>> wanted(count, std::vector<char>(2, 0));
    const std::vector<std::shared_ptr<const TrackField>> none(count, std::make_shared<const TrackField>(std::vector<TrackObstacle>{}));
    CHECK(wobble(wires, wanted, half, apart, order, none, false, false));
    CHECK(wires[2].points.size() == 2);
    const std::vector<std::shared_ptr<const TrackField>> shut(
        count, std::make_shared<const TrackField>(std::vector<TrackObstacle>{{{{{10, -50}, {10, 50}}}, 0.3, true}}));
    CHECK(!wobble(wires, wanted, half, apart, order, shut, false, false));
}

TEST_CASE("track routing: a bus goes along the row that it starts from, right beside it") {
    // The last is the furthest on, and next to the pads.
    std::vector<std::optional<Point2d>> joints;
    for (int i = 0; i < 4; ++i) {
        joints.emplace_back(Point2d(0, i * 2.5));
    }
    std::vector<std::shared_ptr<const TrackField>> fields;
    for (int i = 0; i < 4; ++i) {
        std::vector<TrackObstacle> pads;
        for (int j = 0; j < 4; ++j) {
            if (j != i) {
                pads.push_back(rectangle({-0.8, j * 2.5 - 0.8}, {0.8, j * 2.5 + 0.8}, 0.2));
            }
        }
        fields.push_back(std::make_shared<const TrackField>(std::move(pads)));
    }
    BusLanes lanes{.half = std::vector<double>(4, 0.1), .offsets = {}, .apart = std::vector<std::vector<double>>(4, std::vector<double>(4, 0.2))};
    for (const bool isLastFirst : {true, false}) {
        arrange(lanes, isLastFirst ? std::vector<std::size_t>{3, 2, 1, 0} : std::vector<std::size_t>{0, 1, 2, 3});
        CHECK(std::abs(lanes.offsets[3] - lanes.offsets[0]) > 1.2 - 1e-6);
        CHECK((lanes.offsets[3] < lanes.offsets[0]) == isLastFirst);
        for (const bool isSquare : {false, true}) {
            const auto end = gather(joints, lanes, {0, 1}, {.effort = Gathering::Effort::simple, .isSquare = isSquare}, fields, TrackField({}));
            REQUIRE(end.has_value());
            for (std::size_t i = 0; i < 4; ++i) {
                // One turn each, and then on in line with the row, as near it as there is room for.
                const auto& fan = end->fans[i];
                REQUIRE(fan.size() == 3);
                CHECK(std::abs(fan[1].x() - fan[2].x()) < 1e-9);
                CHECK(std::abs(fan[2].x()) < 2.5);
                CHECK((fan[2].x() < 0) == (end->middle.x() < 0));
            }
            // On whichever side has the last next to the row.
            CHECK((end->middle.x() < 0) == isLastFirst);
        }
    }
}

TEST_CASE("track routing: a wire that comes all the way back turns off at once") {
    CornerPath path{{{0, 0}, {0, 5}, {3, 5}, {-6, 5}, {-6, 9}}, std::vector<double>(5, 0)};
    CornerPath kept = path;
    CHECK(!cutBack(kept, 0.1));
    CHECK(cutBack(path, 0.1, true));
    CHECK(path.points.size() == 4);
    CHECK(std::abs(lengthOf(path) - 15) < 1e-9);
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

TEST_CASE("track routing: how much wires couple is by how far they go beside each other, and how near") {
    const auto two = [](double far, double size) {
        return coupling({{{{0, 0}, {size, 0}}, {0, 0}}, {{{0, far}, {size, far}}, {0, 0}}});
    };
    CHECK(std::abs(two(1, 10) - 10 * (1 - 1.0 / 9)) < 1e-9);
    CHECK(std::abs(two(1, 20) - two(1, 10) * 2) < 1e-9);
    CHECK(two(0.5, 10) > two(1, 10) * 4);
    CHECK(two(3.5, 10) == 0);
    // Straight across, they don't.
    CHECK(coupling({{{{0, 0}, {10, 0}}, {0, 0}}, {{{5, 0.5}, {5, 10}}, {0, 0}}}) < 1e-9);
}

TEST_CASE("track routing: interleaved meanders have the wires of a bus couple least") {
    // Each needs less than the one before it, and the last none.
    std::vector<CornerPath> plain;
    for (int i = 0; i < 6; ++i) {
        plain.push_back({{{0, i * 1.0}, {40.0 + i * 3, i * 1.0}}, {0, 0}});
    }
    const std::vector<double> half(6, 0.1);
    const std::vector<std::vector<double>> apart(6, std::vector<double>(6, 0.2));
    const auto open = std::make_shared<const TrackField>(std::vector<TrackObstacle>());
    const std::vector<char> forwards(6, 0);
    MeanderShape shape;
    const auto balanced = [&](MeanderMode mode) {
        shape.mode = mode;
        std::vector<CornerPath> wires = plain;
        REQUIRE(balance(wires, half, apart, 0.1, shape, forwards, forwards, std::vector(6, open), *open, false));
        CHECK(leastGap(wires, half) > 0.2 - 1e-6);
        for (const CornerPath& wire : wires) {
            CHECK(std::abs(lengthOf(wire) - 55) < 0.1 + 1e-6);
        }
        return wires;
    };
    std::vector<CornerPath> wires = balanced(MeanderMode::Interleaved);
    const double least = coupling(wires);
    for (const MeanderMode mode : {MeanderMode::AtError, MeanderMode::FromStart, MeanderMode::FromEnd, MeanderMode::Centred}) {
        CHECK(least < coupling(balanced(mode)) * 0.9);
    }

    // Some of those are as long as they can be, out where there is nothing, which are known for what they are only by that.
    std::size_t withLong = 0;
    for (std::size_t i = 0; i < wires.size(); ++i) {
        CornerPath some = wires[i];
        straighten(some, half[i], shape.least);
        withLong += std::abs(lengthOf(some) - lengthOf(plain[i])) > 1e-6;
        straighten(wires[i], half[i], shape.least, shape.longest);
        CHECK(std::abs(lengthOf(wires[i]) - lengthOf(plain[i])) < 1e-6);
    }
    CHECK(withLong > 0);
}
