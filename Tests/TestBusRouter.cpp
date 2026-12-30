/// @file
/// Finding what wires on a board start from and the ways of those, one by one and as buses, and laying out again the buses that are on it.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Traces.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/ProjectContext.hpp"
#include "QiCad/Routing/BoardObstacles.hpp"
#include "QiCad/Routing/BusEditing.hpp"
#include "QiCad/Routing/WireRouter.hpp"
#include "TestFramework.hpp"

using qicad::Point2d;
using qicad::ProjectContext;
using qicad::Vector2d;
using namespace qicad::routing;

namespace {

    std::string uuid() {
        static int last = 0;
        return std::format("b0000000-0000-4000-8000-{:012}", ++last);
    }

    /// A footprint with a pad 1 wide and 0.4 high for each of `nets`, the first at `at` and each `pitch` further down.
    std::string column(const Point2d& at, double pitch, const std::vector<std::string>& nets) {
        std::string pads;
        for (std::size_t i = 0; i < nets.size(); ++i) {
            pads += std::format("(pad \"{}\" smd rect (at 0 {}) (size 1 0.4) (layers \"F.Cu\") (net \"{}\") (uuid \"{}\"))", i + 1,
                                static_cast<double>(i) * pitch, nets[i], uuid());
        }
        return std::format("(footprint \"T:P\" (layer \"F.Cu\") (uuid \"{}\") (at {} {}) (attr smd) {})\n", uuid(), at.x(), at.y(), pads);
    }

    std::vector<std::string> data(int count) {
        std::vector<std::string> nets;
        for (int i = 0; i < count; ++i) {
            nets.push_back("Data" + std::to_string(i));
        }
        return nets;
    }

    /// Tracks 0.2 wide, 0.2 apart; those of a pair 0.15 wide, 0.25 apart.
    std::shared_ptr<const ProjectContext> rules() {
        auto project = qicad::Project::parse(
            R"({"meta": {"filename": "p.kicad_pro", "version": 3}, "net_settings": {"meta": {"version": 4}, "classes": [{"name": "Default", "clearance": 0.2,)"
            R"("track_width": 0.2, "diff_pair_width": 0.15, "diff_pair_gap": 0.25, "via_diameter": 0.6, "via_drill": 0.3}]}})");
        REQUIRE(project);
        auto context = std::make_shared<ProjectContext>();
        context->project = std::make_unique<qicad::Project>(std::move(*project));
        context->environment.project = context->project.get();
        return context;
    }

    std::shared_ptr<const RoutedBoard> routed(const ProjectContext& context, std::shared_ptr<const qicad::Board> board) {
        auto out = std::make_shared<RoutedBoard>();
        out->environment = context.boardEnvironment(*board);
        out->board = std::move(board);
        return out;
    }

    /// A 60 mm square board from (100, 100) with `items` on it.
    std::shared_ptr<const RoutedBoard> boardWith(const ProjectContext& context, const std::string& items) {
        auto board = qicad::Board::parse(
            "(kicad_pcb (version 20260206) (generator \"test\") (general (thickness 1.6))"
            "(layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (25 \"Edge.Cuts\" user))\n" +
            items + "(gr_rect (start 100 100) (end 160 160) (stroke (width 0.1) (type default)) (fill no) (layer \"Edge.Cuts\") (uuid \"" + uuid() + "\")))");
        REQUIRE(board);
        return routed(context, std::make_shared<const qicad::Board>(std::move(*board)));
    }

    /// `before` with `wires`, which only turn at sharp corners, as the tracks of one bus.
    std::shared_ptr<const RoutedBoard> withBus(const ProjectContext& context, const RoutedBoard& before, const std::vector<CornerPath>& wires,
                                               const std::vector<std::string>& nets, const std::vector<double>& half) {
        auto items = before.board->items();
        qicad::GroupItem bus;
        bus.uuid = qicad::newUuid();
        for (std::size_t i = 0; i < wires.size(); ++i) {
            const auto trace = qicad::newUuid();
            const auto& points = wires[i].points;
            for (std::size_t k = 1; k < points.size(); ++k) {
                qicad::board::SegmentItem track(qicad::geo::RigidTransform(points[k - 1] - Point2d(0, 0)), "F.Cu");
                track.end = points[k] - points[k - 1];
                track.width = half[i] * 2;
                track.net = qicad::NetName{nets[i]};
                track.trace = qicad::board::TracePlace{.trace = trace, .order = static_cast<double>(k)};
                track.uuid() = qicad::newUuid();
                bus.members.push_back(*track.uuid());
                items.push_back(std::move(track));
            }
        }
        items.push_back(std::move(bus));
        qicad::Board after(*before.board);
        REQUIRE_OK(after.transaction("Draw", [&](auto& m) -> qicad::Result<void> {
            m.setItems(items);
            return {};
        }));
        return routed(context, std::make_shared<const qicad::Board>(std::move(after)));
    }

    double leastBetween(const Point2d& p, const Point2d& a, const Point2d& b) {
        const Vector2d way = b - a;
        const double square = way.dot(way);
        const Vector2d off = p - (a + way * (square > 0 ? std::clamp((p - a).dot(way) / square, 0.0, 1.0) : 0));
        return std::hypot(off.x(), off.y());
    }

    /// How near the edges of the two of `wires` that come nearest are.
    double leastApart(const std::vector<std::vector<Point2d>>& wires, double width) {
        double least = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < wires.size(); ++i) {
            for (std::size_t j = 0; j < wires.size(); ++j) {
                for (std::size_t k = 1; i != j && k < wires[j].size(); ++k) {
                    for (const Point2d& point : wires[i]) {
                        least = std::min(least, leastBetween(point, wires[j][k - 1], wires[j][k]));
                    }
                }
            }
        }
        return least - width;
    }

    bool isAt(const Point2d& point, double x, double y) {
        return std::hypot(point.x() - x, point.y() - y) < 1e-5;
    }

    constexpr double viaPitch = 2.54;

    /// A via for each of the nets of `data(count)`, the first at `at` and each `viaPitch` further down.
    std::string viaColumn(const Point2d& at, std::size_t count) {
        std::string vias;
        for (std::size_t i = 0; i < count; ++i) {
            vias += std::format("(via (at {} {}) (size 0.7) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"Data{}\") (uuid \"{}\"))\n", at.x(),
                                at.y() + viaPitch * static_cast<double>(i), i, uuid());
        }
        return vias;
    }

    /// The wires of the bus of `count` drawn from what is at `from` by a click at each of `clicks`, which have to be clear of each other.
    std::vector<std::vector<Point2d>> clickedAlong(const std::shared_ptr<const ProjectContext>& context, const std::shared_ptr<const RoutedBoard>& board,
                                                   std::size_t count, const Point2d& from, const std::vector<Point2d>& clicks, WireCorners corners) {
        const WireRouter router(context, board);
        const auto joint = router.jointNear(from, 0.1, {"F.Cu"});
        REQUIRE(joint);
        const auto path = router.busPath(*joint, "F.Cu");
        REQUIRE(path);
        WireRoutes routes;
        for (const Point2d& click : clicks) {
            const WireRoutePtr after = routes.empty() ? nullptr : routes.back();
            routes.push_back(
                path->route({.start = after ? after->points.back() : joint->point, .after = after, .end = click, .tolerance = 0.5, .corners = corners}));
            REQUIRE(routes.back()->arrives);
        }
        const auto wires = path->finished(routes);
        REQUIRE(wires);
        REQUIRE(wires->size() == count);
        std::vector<std::vector<Point2d>> shown;
        for (const auto& wire : *wires) {
            shown.push_back(wire->shownPoints());
        }
        CHECK(leastApart(shown, 0.2) > 0.2 - 3e-3);
        return shown;
    }

    /// Eight wires from pads at x = 110 to nearer ones at 150, drawn as a bus.
    struct Drawn {
        std::shared_ptr<const ProjectContext> context = rules();
        std::vector<std::string> nets = data(8);
        std::shared_ptr<const RoutedBoard> empty, board;

        Drawn() {
            empty = boardWith(*context, column({110, 120}, 1.27, nets) + column({150, 132}, 0.8, nets));
            const WireRouter router(context, empty);
            const auto joint = router.jointNear({110, 120}, 0.1, {"F.Cu"});
            REQUIRE(joint);
            const auto path = router.busPath(*joint, "F.Cu");
            REQUIRE(path);
            const auto wires = path->finished({path->route({.start = joint->point, .end = {150, 132}, .tolerance = 0.5})});
            REQUIRE(wires);
            REQUIRE(wires->size() == 8);
            std::vector<CornerPath> ways;
            for (const auto& wire : *wires) {
                ways.push_back({wire->points, std::vector<double>(wire->points.size(), 0)});
            }
            board = withBus(*context, *empty, ways, nets, std::vector<double>(8, 0.1));
        }

        std::vector<qicad::board::Trace> traces() const { return qicad::board::traces(board->board->items()); }

        std::expected<LaidOutBus, BusFailure> with(const BusChange& change) const {
            return layOutBus(traces(), board->board->items(), BusGroup::of(8), change, [this](const std::string& layer, const std::vector<std::string>& of) {
                return std::make_shared<const BusGround>(layer, of, context, [this] { return empty; });
            });
        }

        /// That each of the wires of `laid` goes from its pad to its pad.
        void checkJoined(const LaidOutBus& laid) const {
            REQUIRE(laid.ways.size() == 8);
            for (std::size_t i = 0; i < 8; ++i) {
                Point2d first = laid.ways[i].points.front(), last = laid.ways[i].points.back();
                if (laid.reversed[i]) {
                    std::swap(first, last);
                }
                if (first.x() > last.x()) {
                    std::swap(first, last);
                }
                CHECK(isAt(first, 110, 120 + 1.27 * static_cast<double>(i)));
                CHECK(isAt(last, 150, 132 + 0.8 * static_cast<double>(i)));
            }
        }
    };

    /// That the wires of `laid` are all `gap` apart where they run side by side.
    void checkApart(const LaidOutBus& laid, double gap) {
        const auto layout = layoutOf(laid.ways, laid.half);
        REQUIRE(layout);
        CHECK(std::ranges::all_of(layout->gaps(laid.half), [&](double each) { return std::abs(each - gap) < 1e-3; }));
    }

    std::vector<std::vector<Point2d>> flat(const LaidOutBus& laid) {
        std::vector<std::vector<Point2d>> all;
        for (const CornerPath& way : laid.ways) {
            all.push_back(way.flattened(1e-3));
        }
        return all;
    }

    /// Vias 0.6 wide for the nets of `data(count)`, with room only where `hasRoom` says.
    std::vector<BusVia> viasOf(std::size_t count, const std::function<bool(const Point2d&)>& hasRoom = nullptr) {
        std::vector<BusVia> vias;
        for (const std::string& net : data(static_cast<int>(count))) {
            vias.push_back({net, 0.6, 0.3, hasRoom, nullptr});
        }
        return vias;
    }

    /// That the wires of `row` each end on their via, clear of the others and of the other wires, and that the vias are far enough apart.
    void checkRow(const ViaRow& row, const std::vector<BusVia>& vias) {
        REQUIRE(row.places.size() == vias.size());
        REQUIRE(row.wires.size() == vias.size());
        std::vector<std::vector<Point2d>> shown;
        double leastToVia = std::numeric_limits<double>::infinity(), leastOfVias = leastToVia;
        for (const auto& wire : row.wires) {
            shown.push_back(wire->shownPoints());
            for (std::size_t j = 0; j < vias.size(); ++j) {
                REQUIRE(row.places[j]);
                if (vias[j].net == wire->net) {
                    CHECK(isAt(shown.back().back(), row.places[j]->x(), row.places[j]->y()));
                    continue;
                }
                for (std::size_t k = 1; k < shown.back().size(); ++k) {
                    leastToVia = std::min(leastToVia, leastBetween(*row.places[j], shown.back()[k - 1], shown.back()[k]));
                }
            }
        }
        for (std::size_t i = 0; i < vias.size(); ++i) {
            for (std::size_t j = 0; j < i; ++j) {
                leastOfVias = std::min(leastOfVias, std::hypot(row.places[i]->x() - row.places[j]->x(), row.places[i]->y() - row.places[j]->y()));
            }
        }
        CHECK(leastOfVias > 0.8 - 1e-6);
        CHECK(leastToVia > 0.3 + 0.2 + 0.1 - 3e-3);
        CHECK(leastApart(shown, 0.2) > 0.2 - 3e-3);
    }

    /// What finds ways on the board that `router` is of, once `row` is on it.
    WireRouter routerWith(const std::shared_ptr<const ProjectContext>& context, const WireRouter& router, const std::vector<BusVia>& vias, const ViaRow& row) {
        auto board = router.boardWith(vias, row);
        REQUIRE(board);
        return {context, routed(*context, std::move(board))};
    }

    /// That a bus goes from `row` along `layer` to `end`, clear of the vias; its wires.
    WireRoutes checkOnward(const std::shared_ptr<const ProjectContext>& context, const WireRouter& router, const std::vector<BusVia>& vias, const ViaRow& row,
                           const WireRoutes& made, const std::string& layer, const Point2d& end) {
        const auto path = routerWith(context, router, vias, row).busPath(vias, row, made, layer);
        REQUIRE(path);
        CHECK(path->nets().size() == vias.size());
        const auto route = path->route({.start = *row.places[0], .end = end, .tolerance = 0.5});
        CHECK(route->arrives);
        const auto wires = path->finished({route});
        REQUIRE(wires);
        REQUIRE(wires->size() == vias.size());
        std::vector<std::vector<Point2d>> shown;
        double least = std::numeric_limits<double>::infinity();
        for (const auto& wire : *wires) {
            CHECK(wire->layer == layer);
            shown.push_back(wire->shownPoints());
            for (std::size_t j = 0; j < vias.size(); ++j) {
                if (vias[j].net == wire->net) {
                    CHECK(isAt(shown.back().front(), row.places[j]->x(), row.places[j]->y()));
                    continue;
                }
                for (std::size_t k = 1; k < shown.back().size(); ++k) {
                    least = std::min(least, leastBetween(*row.places[j], shown.back()[k - 1], shown.back()[k]));
                }
            }
        }
        CHECK(least > 0.3 + 0.2 + 0.1 - 3e-3);
        CHECK(leastApart(shown, 0.2) > 0.2 - 3e-3);
        return *wires;
    }

}  // namespace

TEST_CASE("bus router: wires start from the nearest pad, via or track") {
    const auto context = rules();
    const auto board = boardWith(*context, column({110, 120}, 2, {"A", "B"}) +
                                               std::format("(segment (start 120 120) (end 130 120) (width 0.2) (layer \"F.Cu\") (net \"A\") (uuid \"{}\"))\n"
                                                           "(via (at 130 130) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"B\") (uuid \"{}\"))\n",
                                                           uuid(), uuid()));
    const WireRouter router(context, board);
    const auto pad = router.jointNear({110.2, 120.1}, 0, {"F.Cu"});
    REQUIRE(pad);
    CHECK(isAt(pad->point, 110, 120));
    CHECK(pad->net == "A");
    CHECK(pad->isLand);
    CHECK(!router.jointNear({110.2, 120.1}, 0, {"B.Cu"}));
    CHECK(!router.jointNear({110.2, 120.1}, 0, {"F.Cu"}, "B"));
    const auto track = router.jointNear({125, 120.3}, 0.5, {"F.Cu"});
    REQUIRE(track);
    CHECK(isAt(track->point, 125, 120));
    CHECK(!track->isLand);
    const auto via = router.jointNear({130, 130}, 0, {"B.Cu", "F.Cu"});
    REQUIRE(via);
    CHECK(via->layers == std::vector<std::string>({"B.Cu", "F.Cu"}));
    CHECK(!router.jointNear({140, 140}, 1, {"F.Cu"}));
}

TEST_CASE("bus router: a wire keeps clear of a slanted slot where it is, not where its mirror image would be") {
    const auto context = rules();
    // 10 by 1, about (130, 130), anticlockwise as displayed: so up to the right, and down to the left.
    const auto board = boardWith(*context,
                                 "(footprint \"S\" (layer \"F.Cu\") (at 130 130) (pad \"\" np_thru_hole oval (at 0 0 30) (size 10 1) (drill oval 10 1) "
                                 "(layers \"*.Cu\" \"*.Mask\")))\n");
    const WireRouter router(context, board);
    const auto pointsFrom = [&](const Point2d& start) {
        const auto path = router.path(WireJoint{.point = start, .net = "A", .layers = {"F.Cu"}, .reference = {}}, "F.Cu");
        REQUIRE(path);
        const auto route = path->route({.start = start, .end = start + Vector2d(0, 10)});
        CHECK(route->arrives);
        return route->points.size();
    };
    CHECK_EQ(pointsFrom({133, 130}), 2u);
    CHECK(pointsFrom({127, 130}) > 2);
}

TEST_CASE("bus router: a wire goes round what is in its way") {
    const auto context = rules();
    const auto board =
        boardWith(*context, column({110, 120}, 1, {"A"}) + column({150, 120}, 1, {"A"}) + column({130, 118}, 0.5, std::vector<std::string>(9, "X")));
    const WireRouter router(context, board);
    const auto joint = router.jointNear({110, 120}, 0.1, {"F.Cu"});
    REQUIRE(joint);
    CHECK(!router.path(*joint, "Nowhere"));
    // It is the only net like itself.
    CHECK(!router.busPath(*joint, "F.Cu"));
    const auto path = router.path(*joint, "F.Cu");
    REQUIRE(path);
    CHECK(!path->isBus());
    CHECK(path->nets() == std::vector<std::string>({"A"}));
    CHECK(std::abs(path->width() - 0.2) < 1e-9);
    for (const auto corners : {WireCorners::Slanted, WireCorners::Square, WireCorners::SlantedRound, WireCorners::SquareRound}) {
        const auto route = path->route({.start = joint->point, .end = {150, 120}, .corners = corners});
        CHECK(route->arrives);
        CHECK(route->corners == corners);
        REQUIRE(route->points.size() > 2);
        const auto wires = path->finished({route});
        REQUIRE(wires);
        REQUIRE(wires->size() == 1);
        const auto shown = wires->front()->shownPoints();
        CHECK(isAt(shown.front(), 110, 120));
        CHECK(isAt(shown.back(), 150, 120));
        // The pads in the way are from 129.5 to 130.5, and 117.8 to 122.2.
        for (std::size_t i = 1; i < shown.size(); ++i) {
            for (int n = 0; n <= 100; ++n) {
                const Point2d at = shown[i - 1] + (shown[i] - shown[i - 1]) * (n / 100.0);
                const double x = std::max({0.0, 129.5 - at.x(), at.x() - 130.5}), y = std::max({0.0, 117.8 - at.y(), at.y() - 122.2});
                CHECK(std::hypot(x, y) > 0.3 - 2e-3);
            }
        }
    }
}

TEST_CASE("bus router: a bus goes from pads to pads, its wires side by side") {
    const auto context = rules();
    const auto nets = data(8);
    const auto board =
        boardWith(*context, column({110, 120}, 1.27, nets) + column({150, 132}, 0.8, nets) + column({130, 118}, 0.4, std::vector<std::string>(8, "X")));
    const WireRouter router(context, board);
    CHECK(router.busNets("Data3") == nets);
    CHECK(router.busNets("X") == std::vector<std::string>({"X"}));
    const auto joint = router.jointNear({110, 121.27}, 0.1, {"F.Cu"});
    REQUIRE(joint);
    const auto path = router.busPath(*joint, "F.Cu");
    REQUIRE(path);
    CHECK(path->isBus());
    CHECK(path->nets() == nets);
    for (const auto corners : {WireCorners::Slanted, WireCorners::Square, WireCorners::SlantedRound, WireCorners::SquareRound}) {
        const auto first = path->route({.start = joint->point, .end = {122, 126}, .tolerance = 0.5, .corners = corners});
        CHECK(first->arrives);
        CHECK(!first->endsOnJoints());
        CHECK(first->net == "Data1");
        const auto second = path->route({.start = first->points.back(), .after = first, .end = {150, 133.6}, .tolerance = 0.5, .corners = corners});
        CHECK(second->arrives);
        CHECK(second->endsOnJoints());
        const auto wires = path->finished({first, second});
        REQUIRE(wires);
        REQUIRE(wires->size() == 8);
        std::vector<std::vector<Point2d>> shown;
        for (std::size_t i = 0; i < 8; ++i) {
            CHECK((*wires)[i]->net == nets[i]);
            CHECK((*wires)[i]->isOfBus);
            shown.push_back((*wires)[i]->shownPoints());
            CHECK(isAt(shown[i].front(), 110, 120 + 1.27 * static_cast<double>(i)));
            CHECK(isAt(shown[i].back(), 150, 132 + 0.8 * static_cast<double>(i)));
        }
        CHECK(leastApart(shown, 0.2) > 0.2 - 3e-3);
    }
}

TEST_CASE("bus router: wires turn into a bus along the row that they leave, rather than coming together across it first") {
    const std::size_t count = 8;
    const auto context = rules();
    const auto board = boardWith(*context, viaColumn({135, 122}, count));
    for (const auto corners : {WireCorners::Slanted, WireCorners::Square, WireCorners::SlantedRound, WireCorners::SquareRound}) {
        // To the left out of the row and then up past the top of it, or down past the bottom, and then right.
        const double out = corners == WireCorners::Slanted || corners == WireCorners::SlantedRound ? 118 : 126;
        for (const bool isUp : {true, false}) {
            const double far = isUp ? 108 : 154;
            const auto shown = clickedAlong(context, board, count, {135, 122 + viaPitch * 4}, {{out, 122 + viaPitch * 3.5}, {out, far}, {155, far}}, corners);
            for (std::size_t i = 0; i < count; ++i) {
                CHECK(isAt(shown[i].front(), 135, 122 + viaPitch * static_cast<double>(i)));
                // None goes the other way first, nor further out than the lanes beside the row.
                for (std::size_t j = 1; j < shown[i].size(); ++j) {
                    CHECK((shown[i][j].y() - shown[i][j - 1].y()) * (isUp ? -1 : 1) > -1e-6);
                }
                CHECK(std::ranges::all_of(shown[i], [&](const Point2d& point) { return point.x() > 135 - 0.4 * static_cast<double>(count) - 0.5; }));
            }
            // The one furthest on goes straight that way, from within its via.
            CHECK(std::ranges::all_of(shown[isUp ? 0 : count - 1], [&](const Point2d& point) { return point.x() > 135 - 0.35; }));
        }
    }
}

TEST_CASE("bus router: a bus that turns right past the end of the row it goes along is still round there") {
    // So near that all of it as one would be too near the last via, which only the wire on that is.
    const std::size_t count = 13;
    const auto context = rules();
    const auto board = boardWith(*context, viaColumn({132, 116}, count));
    const auto shown = clickedAlong(context, board, count, {132, 116 + viaPitch * 3}, {{128.5, 112.1}, {156, 112.1}}, WireCorners::SlantedRound);
    for (std::size_t i = 0; i < count; ++i) {
        CHECK(isAt(shown[i].front(), 132, 116 + viaPitch * static_cast<double>(i)));
        for (std::size_t j = 1; j < shown[i].size(); ++j) {
            CHECK(shown[i][j].y() < shown[i][j - 1].y() + 1e-6);
            if (j + 1 < shown[i].size()) {
                // No more than the slants turn by, and a little for how arcs are flattened; a square corner has nought.
                const Vector2d in = shown[i][j] - shown[i][j - 1], out = shown[i][j + 1] - shown[i][j];
                CHECK(in.dot(out) > 0.6 * std::hypot(in.x(), in.y()) * std::hypot(out.x(), out.y()));
            }
        }
    }
}

TEST_CASE("bus router: a bus that goes along its row keeps clear of what is past the end of that") {
    // One more via in the row, which is not of the bus, just before it turns: straight up from the nearest that it could go beside the row.
    const std::size_t count = 15;
    const auto context = rules();
    const auto lone = std::format("(via (at 132 116) (size 0.7) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"Other\") (uuid \"{}\"))\n", uuid());
    const auto board = boardWith(*context, lone + viaColumn({132, 116 + viaPitch}, count));
    for (const double over : {112.6, 112.3, 112.1}) {
        const auto shown = clickedAlong(context, board, count, {132, 116 + viaPitch * 10}, {{128.5, over}, {156, over}}, WireCorners::SlantedRound);
        for (const auto& wire : shown) {
            for (std::size_t j = 1; j < wire.size(); ++j) {
                CHECK(wire[j].y() < wire[j - 1].y() + 1e-6);
                CHECK(leastBetween({132, 116}, wire[j - 1], wire[j]) > 0.35 + 0.1 + 0.2 - 3e-3);
            }
        }
    }
}

TEST_CASE("bus router: a square bus that arrives at a click past its row has wires that go on from there") {
    const std::size_t count = 13;
    const auto context = rules();
    const auto lone = std::format("(via (at 132 116) (size 0.7) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"Other\") (uuid \"{}\"))\n", uuid());
    const auto board = boardWith(*context, lone + viaColumn({132, 116 + viaPitch}, count));
    // Up the side of the row that the click is on, and so not over the top of it and back.
    for (const bool isLeft : {true, false}) {
        const auto shown = clickedAlong(context, board, count, {132, 116 + viaPitch * 4}, {{isLeft ? 128.5 : 135.5, 111.5}, {isLeft ? 156.0 : 108.0, 111.5}},
                                        WireCorners::Square);
        for (const auto& wire : shown) {
            CHECK(std::ranges::all_of(wire, [&](const Point2d& point) { return point.y() < 116 || (isLeft ? point.x() < 132.001 : point.x() > 131.999); }));
            CHECK(wire.size() <= 4);
        }
    }
}

TEST_CASE("bus router: a square bus that is taken back the way it came doesn't go there and back") {
    const std::size_t count = 8;
    const auto context = rules();
    const auto board = boardWith(*context, viaColumn({132, 116 + viaPitch}, count));
    const Point2d from{132, 116 + viaPitch * 4};
    for (const auto corners : {WireCorners::Square, WireCorners::SquareRound}) {
        // Out of the left of the row, up, and a little right to the click; then left again.
        for (const double to : {108.0, 120.0}) {
            const auto shown = clickedAlong(context, board, count, from, {{130.5, 111.5}, {to, 111.5}}, corners);
            for (const auto& wire : shown) {
                CHECK(std::abs(wire.back().x() - to) < 1e-5);
                for (std::size_t i = 1; i < wire.size(); ++i) {
                    CHECK(wire[i].x() < wire[i - 1].x() + 1e-6);
                }
            }
        }
        // Not as far back as where it turned, and on up from there.
        const auto less = clickedAlong(context, board, count, from, {{144, 111.5}, {150, 111.5}, {146, 111.5}, {146, 104}}, corners);
        for (const auto& wire : less) {
            CHECK(std::abs(wire.back().y() - 104) < 1e-5);
            CHECK(std::ranges::all_of(wire, [](const Point2d& point) { return point.x() < 146 + 0.2 * 8; }));
        }
    }
}

TEST_CASE("bus router: a bus that has yet to turn again goes where the pointer is, each wire turning into it by itself") {
    const std::size_t count = 8;
    const auto context = rules();
    const auto board = boardWith(*context, viaColumn({135, 122}, count));
    const auto shown = clickedAlong(context, board, count, {135, 122 + viaPitch * 4}, {{126, 122 + viaPitch * 3.5}, {126, 108}}, WireCorners::Square);
    double sum = 0;
    for (const auto& wire : shown) {
        // Straight out, and up.
        CHECK(wire.size() == 3);
        CHECK(std::abs(wire.back().y() - 108) < 1e-5);
        sum += wire.back().x();
    }
    CHECK(std::abs(sum / static_cast<double>(count) - 126) < 1e-5);
}

TEST_CASE("bus router: a bus turns along the row that it ends on, rather than going apart across it") {
    const std::size_t count = 8;
    const auto context = rules();

    struct Clicked {
        double row, turn;
        WireCorners corners;
    };

    // Up from one row, over, and down beside another. In the last the start has no room until the end turns so.
    for (const Clicked& each :
         {Clicked{140, 155, WireCorners::Slanted}, Clicked{140, 150, WireCorners::Square}, Clicked{140, 155, WireCorners::SlantedRound},
          Clicked{140, 150, WireCorners::SquareRound}, Clicked{150, 130, WireCorners::Square}}) {
        const auto board = boardWith(*context, viaColumn({112, 130}, count) + viaColumn({each.row, 122}, count));
        const auto shown =
            clickedAlong(context, board, count, {112, 130 + viaPitch * 4}, {{109, 112}, {each.turn, 112}, {each.row, 122 + viaPitch * 3}}, each.corners);
        for (std::size_t i = 0; i < count; ++i) {
            const Point2d &from = shown[i].front(), &to = shown[i].back();
            CHECK(isAt(from, 112, 130 + viaPitch * static_cast<double>(i)));
            CHECK(isAt(to, each.row, 122 + viaPitch * static_cast<double>(i)));
            // Neither end is gone past and come back to.
            const double middle = (112 + each.row) / 2;
            CHECK(std::ranges::none_of(shown[i], [&](const Point2d& point) { return point.y() > (point.x() < middle ? from : to).y() + 1e-6; }));
        }
    }
}

TEST_CASE("bus router: a differential pair is as wide and as far apart as those are") {
    const auto context = rules();
    const auto board = boardWith(*context, column({110, 120}, 1, {"USB+", "USB-"}));
    const WireRouter router(context, board);
    const auto joint = router.jointNear({110, 120}, 0.1, {"F.Cu"});
    REQUIRE(joint);
    const auto path = router.busPath(*joint, "F.Cu");
    REQUIRE(path);
    CHECK(std::abs(path->width() - 0.55) < 1e-6);
}

TEST_CASE("bus router: a bus is laid out again with a change made to it") {
    const Drawn drawn;
    const auto apart = drawn.with({.what = BusChange::What::Spacing, .value = 0.45});
    REQUIRE(apart);
    drawn.checkJoined(*apart);
    checkApart(*apart, 0.45);
    CHECK(leastApart(flat(*apart), 0.2) > 0.2 - 3e-3);

    const auto wider = drawn.with({.what = BusChange::What::Width, .value = 0.3});
    REQUIRE(wider);
    drawn.checkJoined(*wider);
    CHECK(std::ranges::all_of(wider->half, [](double half) { return std::abs(half - 0.15) < 1e-9; }));
    CHECK(leastApart(flat(*wider), 0.3) > 0.2 - 3e-3);

    const auto round = drawn.with({.what = BusChange::What::CornerRadius, .value = 1});
    REQUIRE(round);
    drawn.checkJoined(*round);
    CHECK(std::ranges::any_of(round->ways, [](const CornerPath& way) { return std::ranges::any_of(way.radii, [](double radius) { return radius > 0.9; }); }));

    const auto nearer = drawn.with({.what = BusChange::What::Spacing, .value = 0.1});
    REQUIRE(!nearer);
    CHECK(nearer.error().message == "The wires of the bus have to be at least 0.2 mm apart");
    CHECK(!nearer.error().nearestSpread);
    CHECK(!drawn.with({.what = BusChange::What::Spacing, .value = 9}));
}

TEST_CASE("bus router: a bus that goes along the rows it leaves and comes to is round all along, and stays so when laid out again") {
    const auto context = rules();
    const auto nets = data(8);
    /// The wires drawn from the row at x = 115 by `clicks`.
    const auto drawn = [&](const std::shared_ptr<const RoutedBoard>& board, const std::vector<Point2d>& clicks, WireCorners corners) {
        const WireRouter router(context, board);
        const auto joint = router.jointNear({115, 110 + viaPitch * 3}, 0.1, {"F.Cu"});
        REQUIRE(joint);
        const auto path = router.busPath(*joint, "F.Cu");
        REQUIRE(path);
        WireRoutes routes;
        for (const Point2d& click : clicks) {
            const WireRoutePtr after = routes.empty() ? nullptr : routes.back();
            routes.push_back(
                path->route({.start = after ? after->points.back() : joint->point, .after = after, .end = click, .tolerance = 0.5, .corners = corners}));
        }
        const auto wires = path->finished(routes);
        REQUIRE(wires);
        REQUIRE(wires->size() == nets.size());
        std::vector<CornerPath> ways;
        for (const auto& wire : *wires) {
            REQUIRE(wire->path);
            ways.push_back(*wire->path);
        }
        return ways;
    };
    const auto checkRound = [](const std::vector<CornerPath>& ways) {
        for (const CornerPath& way : ways) {
            CHECK(std::ranges::all_of(std::views::iota(std::size_t(1), way.points.size() - 1), [&](std::size_t i) { return way.radii[i] > 0.15; }));
        }
    };
    const auto one = boardWith(*context, viaColumn({115, 110}, 8));
    for (const WireCorners corners : {WireCorners::SquareRound, WireCorners::SlantedRound}) {
        for (const Point2d& to : {Point2d(137, 150), Point2d(137, 105)}) {
            checkRound(drawn(one, {to}, corners));
        }
    }

    const auto empty = boardWith(*context, viaColumn({115, 110}, 8) + viaColumn({150, 125}, 8));
    const auto ways = drawn(empty, {{132, 119}, {150, 125 + viaPitch * 3}}, WireCorners::SquareRound);
    checkRound(ways);
    const auto board = withBus(*context, *empty, ways, nets, std::vector<double>(8, 0.1));
    const auto& items = board->board->items();
    const auto with = [&](const BusChange& change) {
        return layOutBus(qicad::board::traces(items), items, BusGroup::of(8), change, [&](const std::string& layer, const std::vector<std::string>& of) {
            return std::make_shared<const BusGround>(layer, of, context, [&] { return empty; });
        });
    };
    for (const double radius : {1.0, 2.0}) {
        const auto laid = with({.what = BusChange::What::CornerRadius, .value = radius});
        REQUIRE(laid);
        checkRound(laid->ways);
        const auto layout = layoutOf(laid->ways, laid->half);
        REQUIRE(layout);
        CHECK(std::abs(layout->radius - radius) < 0.02);
        // The outermost goes further round than the innermost, for them to stay side by side.
        CHECK(std::ranges::any_of(laid->ways, [&](const CornerPath& way) { return std::ranges::max(way.radii) > radius + 2; }));
    }
    // With no room for that, each goes round by itself.
    for (const double gap : {0.45, 1.5}) {
        const auto laid = with({.what = BusChange::What::Spacing, .value = gap});
        REQUIRE(laid);
        checkApart(*laid, gap);
        CHECK(leastApart(flat(*laid), 0.2) > 0.2 - 3e-3);
    }
}

TEST_CASE("bus router: a bus goes by where it runs, and not by stubs at pads that are nearer together") {
    std::vector<CornerPath> ways;
    for (int i = 0; i < 4; ++i) {
        const double pad = 125 + 0.6 * i, lane = 124.55 + 0.9 * i;
        ways.push_back({{{110, pad}, {110.4, pad}, {110.4, lane}, {145.6, lane}, {145.6, pad}, {146.0 + i, pad}}, std::vector<double>(6, 0)});
    }
    const std::vector<double> half(4, 0.1);
    const auto layout = layoutOf(ways, half);
    REQUIRE(layout);
    for (const double gap : layout->gaps(half)) {
        CHECK(std::abs(gap - 0.7) < 1e-6);
    }
}

TEST_CASE("bus router: a bus that some wires leave is laid out again") {
    // Half of its wires end on a part, and the others go on past it and stop on nothing: their ways are found again as if they were being drawn, which looks for
    // what is where they are to end.
    const auto context = rules();
    const auto nets = data(6);
    const std::vector<std::string> some{nets.begin(), nets.begin() + 3};
    const auto empty = boardWith(*context, column({110, 120}, 1.27, nets) + column({130, 120}, 1.27, some));
    std::vector<CornerPath> ways;
    for (int i = 0; i < 6; ++i) {
        const double y = 120 + 1.27 * i, together = 122 + 0.4 * i, before = 113 + std::abs(y - together), after = 126 - std::abs(y - together);
        std::vector<Point2d> points{{110, y}, {113, y}, {before, together}};
        if (i < 3) {
            points.insert(points.end(), {{after, together}, {126, y}, {130, y}});
        } else {
            points.push_back({140, together});
        }
        ways.push_back({points, std::vector<double>(points.size(), 0)});
    }
    const auto board = withBus(*context, *empty, ways, nets, std::vector<double>(6, 0.1));
    const auto& items = board->board->items();
    const auto traces = qicad::board::traces(items);
    REQUIRE(traces.size() == 6);
    for (const double gap : {0.25, 0.3}) {
        const auto laid = layOutBus(traces, items, BusGroup::of(6), {.what = BusChange::What::Spacing, .value = gap},
                                    [&](const std::string& layer, const std::vector<std::string>& of) {
                                        return std::make_shared<const BusGround>(layer, of, context, [&] { return empty; });
                                    });
        REQUIRE(laid);
        REQUIRE(laid->ways.size() == 6);
        // Those that leave, and the others, are each side by side; there may be more room between the two.
        const auto middle = laid->ways.begin() + 3;
        checkApart({.ways = {laid->ways.begin(), middle}, .reversed = {}, .half = {0.1, 0.1, 0.1}, .matching = {}}, gap);
        checkApart({.ways = {middle, laid->ways.end()}, .reversed = {}, .half = {0.1, 0.1, 0.1}, .matching = {}}, gap);
        CHECK(leastApart(flat(*laid), 0.2) > 0.2 - 3e-3);
        for (std::size_t i = 0; i < 6; ++i) {
            const auto& points = laid->ways[i].points;
            const Point2d first = laid->reversed[i] ? points.back() : points.front(), last = laid->reversed[i] ? points.front() : points.back();
            const Point2d from = first.x() < last.x() ? first : last, to = first.x() < last.x() ? last : first;
            CHECK(isAt(from, 110, 120 + 1.27 * static_cast<double>(i)));
            if (i < 3) {
                CHECK(isAt(to, 130, 120 + 1.27 * static_cast<double>(i)));
            } else {
                CHECK(std::hypot(to.x() - 140, to.y() - 123.6) < 3);
            }
        }
    }
}

TEST_CASE("bus router: the lengths of a bus are balanced, or how near they can be is said") {
    const Drawn drawn;
    const auto spreadOf = [](const LaidOutBus& laid) {
        return BusWires{.paths = laid.ways}.spread();
    };
    const auto level = drawn.with({.what = BusChange::What::LengthSpread, .value = 0.1});
    if (level) {
        drawn.checkJoined(*level);
        CHECK(spreadOf(*level) < 0.1 + 1e-3);
        CHECK(leastApart(flat(*level), 0.2) > 0.2 - 3e-3);
    } else {
        REQUIRE(level.error().nearestSpread);
        const auto nearest = drawn.with({.what = BusChange::What::LengthSpread, .value = *level.error().nearestSpread});
        REQUIRE(nearest);
        CHECK(spreadOf(*nearest) < *level.error().nearestSpread + 1e-3);
    }

    // Only the settings of one that isn't balanced change with its meanders.
    qicad::board::BusMeanders meanders;
    meanders.sides = qicad::board::BusMeanders::Sides::Left;
    const auto only = drawn.with({.what = BusChange::What::Meanders, .meanders = meanders});
    REQUIRE(only);
    CHECK(only->ways.empty());
    CHECK(only->matching.meanders.sides == qicad::board::BusMeanders::Sides::Left);
}

TEST_CASE("bus router: what was prepared for a bus changes nothing about it") {
    const Drawn drawn;
    const auto& items = drawn.board->board->items();
    const auto traces = drawn.traces();
    const BusChange change{.what = BusChange::What::LengthSpread, .value = 0.5};
    const auto plain = drawn.with(change);
    const auto ground = std::make_shared<const BusGround>("F.Cu", drawn.nets, drawn.context, [&] { return drawn.empty; });
    prepareBus(traces, items, BusGroup::of(8), ground, [] { return false; });
    const auto prepared = layOutBus(traces, items, BusGroup::of(8), change, [&](const auto&, const auto&) { return ground; });
    REQUIRE(plain.has_value() == prepared.has_value());
    if (plain) {
        REQUIRE(plain->ways.size() == prepared->ways.size());
        for (std::size_t i = 0; i < plain->ways.size(); ++i) {
            CHECK(plain->ways[i].points == prepared->ways[i].points);
            CHECK(plain->ways[i].radii == prepared->ways[i].radii);
        }
    }
}

namespace {

    /// Wires that turn twice, on nothing at either end: one, a pair, and another, `gap` apart but for the pair.
    struct Nested {
        std::shared_ptr<const ProjectContext> context = rules();
        std::vector<std::string> nets{"A", "B", "C", "D"};
        std::vector<double> half = std::vector<double>(4, 0.1);
        std::shared_ptr<const RoutedBoard> empty = boardWith(*context, "");
        std::vector<CornerPath> ways;

        explicit Nested(double gap = 1) {
            for (const double off : {0.0, gap + 0.2, gap + 0.6, gap * 2 + 0.8}) {
                ways.push_back({{Point2d(105, 110 + off), Point2d(140 - off, 110 + off), Point2d(140 - off, 150)}, {0, 0, 0}});
            }
        }

        /// The one, the pair and the other, as `outer` and `inner` say.
        static BusGroup group(const qicad::board::LengthMatching& outer, const qicad::board::LengthMatching& inner, bool isInner = false) {
            return {.wires = {0, 3}, .groups = {{.wires = {1, 2}, .matching = inner, .isChosen = isInner}}, .matching = outer, .isChosen = !isInner};
        }

        std::expected<LaidOutBus, BusFailure> with(const std::vector<CornerPath>& from, const BusGroup& group, const BusChange& change) const {
            const auto board = withBus(*context, *empty, from, nets, half);
            const auto& items = board->board->items();
            return layOutBus(qicad::board::traces(items), items, group, change, [this](const std::string& layer, const std::vector<std::string>& of) {
                return std::make_shared<const BusGround>(layer, of, context, [this] { return empty; });
            });
        }
    };

    /// How far any of `a` is from `b`, at the most.
    double furthestFrom(const std::vector<Point2d>& a, const std::vector<Point2d>& b) {
        double most = 0;
        for (const Point2d& point : a) {
            double least = std::numeric_limits<double>::infinity();
            for (std::size_t k = 1; k < b.size(); ++k) {
                least = std::min(least, leastBetween(point, b[k - 1], b[k]));
            }
            most = std::max(most, least);
        }
        return most;
    }

    double lengthBetween(const std::vector<CornerPath>& ways, const std::vector<std::size_t>& some) {
        std::vector<CornerPath> own;
        for (const std::size_t i : some) {
            own.push_back(ways[i]);
        }
        return BusWires{.paths = own}.spread();
    }

    constexpr auto slanted = qicad::board::BusMeanders::Style::Slanted;
    constexpr auto square = qicad::board::BusMeanders::Style::Square;

}  // namespace

TEST_CASE("bus router: a pair in a group is as long as the rest of it by meanders that it has as one") {
    using qicad::board::LengthMatching;
    using Mode = qicad::board::BusMeanders::Mode;
    const Nested nested;
    for (const auto style : {slanted, square}) {
        for (const Mode mode : {Mode::AtError, Mode::FromStart, Mode::Interleaved}) {
            const LengthMatching outer{.meanders = {.furthest = 2, .longest = 6, .style = style, .mode = mode}};
            const LengthMatching inner{.within = 0.1, .meanders = {.furthest = 1, .longest = 3, .style = style}};
            const auto laid = nested.with(nested.ways, Nested::group(outer, inner), {.what = BusChange::What::LengthSpread, .value = 0.5});
            REQUIRE(laid);
            REQUIRE(laid->ways.size() == 4);
            CHECK(laid->matching.within == 0.5);
            CHECK(lengthBetween(laid->ways, {0, 1, 2, 3}) < 0.5 + 1e-3);
            CHECK(lengthBetween(laid->ways, {1, 2}) < 0.1 + 1e-3);
            const auto lines = flat(*laid);
            CHECK(leastApart(lines, 0.2) > 0.2 - 3e-3);
            // They go beside each other in those of the group, only as far off as their own have them.
            CHECK(furthestFrom(lines[1], lines[2]) < 1.0 + 0.4 + 0.4);
            CHECK(furthestFrom(lines[1], nested.ways[1].points) > 0.3);

            // And without, they are as they were.
            BusGroup made = Nested::group(laid->matching, inner);
            made.groups[0].matching.within = std::nullopt;
            const auto plain = nested.with(laid->ways, made, {.what = BusChange::What::NoLengthSpread});
            REQUIRE(plain);
            CHECK(!plain->matching.within);
            for (std::size_t i = 0; i < 4; ++i) {
                CHECK(furthestFrom(plain->ways[i].points, nested.ways[i].points) < 5e-3);
                CHECK(plain->ways[i].points.size() == 3);
            }
        }
    }
}

TEST_CASE("bus router: groups are matched through as many as they are in, and are as they were without") {
    using qicad::board::LengthMatching;
    const Nested nested;
    const LengthMatching like{.within = 0.4, .meanders = {.furthest = 2, .longest = 6, .style = square}};
    LengthMatching pair = like;
    pair.within = 0.05;
    BusGroup group{
        .wires = {0},
        .groups = {{.wires = {3}, .groups = {{.wires = {1, 2}, .matching = pair}}, .matching = like}},
        .matching = {.meanders = like.meanders},
        .isChosen = true};
    const auto laid = nested.with(nested.ways, group, {.what = BusChange::What::LengthSpread, .value = 1});
    REQUIRE(laid);
    CHECK(lengthBetween(laid->ways, {0, 1, 2, 3}) < 1 + 1e-3);
    CHECK(lengthBetween(laid->ways, {1, 2, 3}) < 0.4 + 1e-3);
    CHECK(lengthBetween(laid->ways, {1, 2}) < 0.05 + 1e-3);
    const auto lines = flat(*laid);
    CHECK(leastApart(lines, 0.2) > 0.2 - 3e-3);
    // The pair stays one all along.
    CHECK(furthestFrom(lines[1], lines[2]) < 1);

    group.groups[0].matching.within = std::nullopt;
    group.groups[0].groups[0].matching.within = std::nullopt;
    const auto plain = nested.with(laid->ways, group, {.what = BusChange::What::NoLengthSpread});
    REQUIRE(plain);
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(furthestFrom(plain->ways[i].points, nested.ways[i].points) < 5e-3);
        CHECK(plain->ways[i].points.size() == 3);
    }
}

TEST_CASE("bus router: a group in another is matched by itself where only it is to be") {
    const Nested nested;
    const auto laid = nested.with(nested.ways, Nested::group({}, {}, true), {.what = BusChange::What::LengthSpread, .value = 0.05});
    REQUIRE(laid);
    CHECK(lengthBetween(laid->ways, {1, 2}) < 0.05 + 1e-3);
    CHECK(laid->ways[0].points.size() == 3);
    CHECK(laid->ways[3].points.size() == 3);
}

TEST_CASE("bus router: the wires of each group are as far apart as it lets them be") {
    using qicad::board::LengthMatching;
    const Nested nested;
    const auto gapsOf = [&](const LaidOutBus& laid) {
        const auto layout = layoutOf(laid.ways, laid.half);
        REQUIRE(layout);
        auto gaps = layout->gaps(laid.half);
        std::ranges::sort(gaps);
        return gaps;
    };
    const auto isNear = [](double a, double b) {
        return std::abs(a - b) < 1e-3;
    };
    // As they are now.
    const auto same = nested.with(nested.ways, Nested::group({}, {}), {.what = BusChange::What::Separations, .leastSeparation = 0.8, .mostSeparation = 1.5});
    REQUIRE(same);
    CHECK(same->ways.empty());
    CHECK(same->matching.leastSeparation == 0.8);

    const auto nearer = nested.with(nested.ways, Nested::group({}, {}), {.what = BusChange::What::Separations, .mostSeparation = 0.7});
    REQUIRE(nearer);
    auto gaps = gapsOf(*nearer);
    CHECK((isNear(gaps[0], 0.2) && isNear(gaps[1], 0.7) && isNear(gaps[2], 0.7)));

    const auto further = nested.with(nested.ways, Nested::group({}, {}, true), {.what = BusChange::What::Separations, .leastSeparation = 0.4});
    REQUIRE(further);
    gaps = gapsOf(*further);
    CHECK((isNear(gaps[0], 0.4) && isNear(gaps[1], 1) && isNear(gaps[2], 1)));

    const LengthMatching limits{.leastSeparation = 0.8, .mostSeparation = 1.5};
    const auto spaced = nested.with(nested.ways, Nested::group(limits, {}), {.what = BusChange::What::Spacing, .value = 1.4});
    REQUIRE(spaced);
    gaps = gapsOf(*spaced);
    CHECK((isNear(gaps[0], 0.2) && isNear(gaps[1], 1.4) && isNear(gaps[2], 1.4)));
    CHECK(!nested.with(nested.ways, Nested::group(limits, {}), {.what = BusChange::What::Spacing, .value = 1.6}));
    CHECK(!nested.with(nested.ways, Nested::group(limits, {}), {.what = BusChange::What::Spacing, .value = 0.5}));
    CHECK(!nested.with(nested.ways, Nested::group({}, {}), {.what = BusChange::What::Separations, .leastSeparation = 2, .mostSeparation = 1}));
    const auto tight = nested.with(nested.ways, Nested::group({}, {}), {.what = BusChange::What::Separations, .mostSeparation = 0.1});
    REQUIRE(!tight);
    CHECK(tight.error().message.find("by the design rules") != std::string::npos);

    // Made as long as each other, they stay so.
    const auto level = nested.with(nested.ways, Nested::group(limits, {.mostSeparation = 0.2}), {.what = BusChange::What::LengthSpread, .value = 0.5});
    REQUIRE(level);
    CHECK(lengthBetween(level->ways, {0, 1, 2, 3}) < 0.5 + 1e-3);
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(level->ways[i].points.front() == nested.ways[i].points.front());
    }
}

TEST_CASE("bus router: a trace is made as long as it is to be, and as it was again") {
    using qicad::board::BusMeanders;
    using qicad::board::LengthMatching;
    const auto context = rules();
    const auto empty = boardWith(*context, "");
    const CornerPath way{{Point2d(110, 130), Point2d(150, 130)}, {0, 0}};
    const auto with = [&](const CornerPath& from, const LengthMatching& matching, const std::optional<LengthMatching>& made = std::nullopt) {
        const auto board = withBus(*context, *empty, {from}, {"A"}, {0.1});
        const auto& items = board->board->items();
        return layOutTrace(qicad::board::traces(items).front(), items, matching, made, [&](const std::string& layer, const std::vector<std::string>& of) {
            return std::make_shared<const BusGround>(layer, of, context, [&] { return empty; });
        });
    };
    for (const auto style : {slanted, square}) {
        for (const auto mode : {BusMeanders::Mode::FromStart, BusMeanders::Mode::FromEnd, BusMeanders::Mode::Centred, BusMeanders::Mode::AtError}) {
            const LengthMatching matching{.length = 50.3, .within = 0.2, .meanders = {.style = style, .mode = mode}};
            const auto laid = with(way, matching);
            REQUIRE(laid);
            REQUIRE(laid->ways.size() == 1);
            CHECK(std::abs(lengthOf(laid->ways[0]) - 50.3) < 0.01);
            CHECK(laid->matching == matching);
            // Another length, and none.
            LengthMatching other = matching;
            other.length = 45;
            const auto shorter = with(laid->ways[0], other, matching);
            REQUIRE(shorter);
            CHECK(std::abs(lengthOf(shorter->ways[0]) - 45) < 0.01);
            const auto plain = with(laid->ways[0], {}, matching);
            REQUIRE(plain);
            CHECK(plain->ways[0].points.size() == 2);
        }
    }
    const auto shorter = with(way, {.length = 30});
    REQUIRE(!shorter);
    CHECK(shorter.error().nearestLength == 40.0);
    const auto endless = with(way, {.length = 5000});
    REQUIRE(!endless);
    REQUIRE(endless.error().nearestLength);
    const auto longest = with(way, {.length = endless.error().nearestLength});
    REQUIRE(longest);
    CHECK(std::abs(lengthOf(longest->ways[0]) - *endless.error().nearestLength) < 0.1 + 1e-3);
}

TEST_CASE("bus router: a net put in a bus gets the wire that it has, or a new one") {
    const auto context = rules();
    const auto nets = data(4);
    const std::vector<std::string> three{nets.begin(), nets.end() - 1};
    const auto empty = boardWith(*context, column({110, 120}, 1.27, nets) + column({150, 120}, 1.27, nets));
    std::vector<CornerPath> ways;
    for (int i = 0; i < 3; ++i) {
        ways.push_back({{Point2d(110, 120 + 1.27 * i), Point2d(150, 120 + 1.27 * i)}, {0, 0}});
    }
    const auto board = withBus(*context, *empty, ways, three, std::vector<double>(3, 0.1));
    const auto traces = qicad::board::traces(board->board->items());
    REQUIRE(traces.size() == 3);

    const auto made = wireForBus("Data3", traces, board, context);
    REQUIRE(made);
    CHECK(!made->found);
    REQUIRE(made->routes.size() == 1);
    CHECK(made->routes[0]->net == "Data3");
    CHECK(isAt(made->routes[0]->points.front(), 110, 123.81) || isAt(made->routes[0]->points.front(), 150, 123.81));

    // One there already that is of no bus is put in it; but not one of another.
    const auto taken = wireForBus("Data2", {traces[0], traces[1]}, board, context);
    REQUIRE(!taken);
    CHECK(taken.error() == "The wire of Data2 is of another bus");
    const auto two = withBus(*context, *empty, {ways[0], ways[1]}, {"Data0", "Data1"}, {0.1, 0.1});
    const auto apart = withBus(*context, *two, {ways[2]}, {"Data2"}, {0.1});
    const auto all = qicad::board::traces(apart->board->items());
    REQUIRE(all.size() == 3);
    const auto found = wireForBus("Data2", {all[0], all[1]}, apart, context);
    REQUIRE(found);
    REQUIRE(found->found);
    CHECK(*found->found == all[2]);

    const auto twice = wireForBus("Data1", traces, board, context);
    REQUIRE(!twice);
    CHECK(twice.error() == "The bus already has a wire of Data1");
    CHECK(!wireForBus("Nothing", traces, board, context));
}

TEST_CASE("bus router: a bus goes on along another layer from a row of vias") {
    const auto context = rules();
    const auto nets = data(8);
    const auto board = boardWith(*context, column({110, 120}, 1.27, nets));
    const WireRouter router(context, board);
    const auto joint = router.jointNear({110, 120}, 0.1, {"F.Cu"});
    REQUIRE(joint);
    const auto path = router.busPath(*joint, "F.Cu");
    REQUIRE(path);
    const auto vias = viasOf(8);
    for (const auto corners : {WireCorners::Slanted, WireCorners::SquareRound}) {
        const auto row = router.viaRow(*path, "F.Cu", {}, {.start = joint->point, .end = {130, 125}, .tolerance = 0.5, .corners = corners}, vias, 0.25);
        REQUIRE(row);
        CHECK(std::ranges::all_of(row->isNew, [](char each) { return each != 0; }));
        checkRow(*row, vias);
        // About where it was asked for.
        CHECK(std::ranges::all_of(row->places, [](const auto& place) { return std::hypot(place->x() - 130, place->y() - 125) < 5; }));
        checkOnward(context, router, vias, *row, row->wires, "B.Cu", {150, 125});
        checkOnward(context, router, vias, *row, row->wires, "B.Cu", {130, 150});
        // Back past what it started from, over there.
        checkOnward(context, router, vias, *row, row->wires, "B.Cu", {103, 125});
    }
}

TEST_CASE("bus router: vias go on from the clicks before them, and past vias that are there") {
    const auto context = rules();
    const auto nets = data(8);
    const auto board =
        boardWith(*context, column({110, 120}, 1.27, nets) +
                                std::format("(via (at 118 124.6) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"X\") (uuid \"{}\"))\n", uuid()));
    const WireRouter router(context, board);
    const auto joint = router.jointNear({110, 120}, 0.1, {"F.Cu"});
    REQUIRE(joint);
    const auto path = router.busPath(*joint, "F.Cu");
    REQUIRE(path);
    const auto vias = viasOf(8);
    const auto first = path->route({.start = joint->point, .end = {125, 124.5}, .tolerance = 0.5});
    REQUIRE(first->arrives);
    // On from the click, and at it.
    for (const Point2d& end : {Point2d(125, 140), Point2d(138, 124.5), first->points.back()}) {
        const auto row = router.viaRow(*path, "F.Cu", {first}, {.start = first->points.back(), .end = end, .tolerance = 0.5}, vias, 0.25);
        REQUIRE(row);
        checkRow(*row, vias);
        checkOnward(context, router, vias, *row, row->wires, "B.Cu", {150, 150});
    }
}

TEST_CASE("bus router: vias go where there is room for them") {
    const auto context = rules();
    const auto nets = data(8);
    const auto board = boardWith(*context, column({110, 120}, 0.5, nets));
    const WireRouter router(context, board);
    const auto joint = router.jointNear({110, 120}, 0.1, {"F.Cu"});
    REQUIRE(joint);
    const auto path = router.busPath(*joint, "F.Cu");
    REQUIRE(path);
    const WireRequest request{.start = joint->point, .end = {130, 121.75}, .tolerance = 0.5};
    // In a strip that a straight row across it, 5.6 long, doesn't fit in.
    const auto isInStrip = [](const Point2d& at) {
        return std::abs(at.y() - 121.75) < 2.4;
    };
    const auto narrow = viasOf(8, isInStrip);
    const auto row = router.viaRow(*path, "F.Cu", {}, request, narrow, 0.25);
    REQUIRE(row);
    checkRow(*row, narrow);
    CHECK(std::ranges::all_of(row->places, [&](const auto& place) { return isInStrip(*place); }));
    checkOnward(context, router, narrow, *row, row->wires, "B.Cu", {150, 121.75});
    // Past something there.
    const auto isPast = [](const Point2d& at) {
        return at.x() > 132;
    };
    const auto further = viasOf(8, isPast);
    const auto past = router.viaRow(*path, "F.Cu", {}, request, further, 0.25);
    REQUIRE(past);
    checkRow(*past, further);
    CHECK(std::ranges::all_of(past->places, [&](const auto& place) { return isPast(*place); }));
    // Nowhere.
    CHECK(!router.viaRow(*path, "F.Cu", {}, request, viasOf(8, [](const Point2d&) { return false; }), 0.25));
    // Far enough apart for their holes.
    const auto apart = router.viaRow(*path, "F.Cu", {}, request, viasOf(8), 1);
    REQUIRE(apart);
    CHECK(std::hypot(apart->places[0]->x() - apart->places[1]->x(), apart->places[0]->y() - apart->places[1]->y()) > 1.3 - 1e-6);
}

TEST_CASE("bus router: a bus changes layers on the vias that it ends on or starts from, and back again") {
    const auto context = rules();
    const auto nets = data(8);
    const auto board = boardWith(*context, column({110, 120}, 1.27, nets) + viaColumn({130, 116}, 8));
    const WireRouter router(context, board);
    const auto joint = router.jointNear({110, 120}, 0.1, {"F.Cu"});
    REQUIRE(joint);
    const auto path = router.busPath(*joint, "F.Cu");
    REQUIRE(path);
    auto vias = viasOf(8, [](const Point2d&) { return false; });
    // There is no room for vias on the pads, nor anything that joins their layers.
    const WireRequest there{.start = joint->point, .end = joint->point};
    CHECK(!router.viaRow(*path, "F.Cu", {}, there, vias, 0.25));
    const auto onPads = router.viaRow(*path, "F.Cu", {}, there, viasOf(8), 0.25);
    REQUIRE(onPads);
    CHECK(onPads->wires.empty());
    CHECK(isAt(*onPads->places[7], 110, 120 + 7 * 1.27));
    checkOnward(context, router, viasOf(8), *onPads, {}, "B.Cu", {120, 140});
    for (BusVia& via : vias) {
        via.isJoined = [](const Point2d& at) {
            return std::abs(at.x() - 130) < 1e-6;
        };
    }
    const auto row = router.viaRow(*path, "F.Cu", {}, {.start = joint->point, .end = {130, 116}, .tolerance = 0.5}, vias, 0.25);
    REQUIRE(row);
    CHECK(std::ranges::none_of(row->isNew, [](char each) { return each != 0; }));
    CHECK(isAt(*row->places[7], 130, 116 + 7 * viaPitch));
    // On the other side, then up through more to the first, and across the wires' own way there.
    const WireRouter beyond = routerWith(context, router, vias, *row);
    const auto over = beyond.busPath(vias, *row, row->wires, "B.Cu");
    REQUIRE(over);
    const auto more = viasOf(8);
    const auto up = beyond.viaRow(*over, "B.Cu", {}, {.start = *row->places[0], .end = {145, 125}, .tolerance = 0.5}, more, 0.25);
    REQUIRE(up);
    checkRow(*up, more);
    WireRoutes made = row->wires;
    made.insert(made.end(), up->wires.begin(), up->wires.end());
    checkOnward(context, beyond, more, *up, made, "F.Cu", {145, 150});
}
