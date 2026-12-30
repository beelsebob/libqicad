/// @file
/// Where there is room for vias on a board, and how big its rules have them.
#include <cmath>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/ProjectContext.hpp"
#include "QiCad/Routing/BoardObstacles.hpp"
#include "QiCad/Routing/ViaRoom.hpp"
#include "QiCad/Routing/WireRouter.hpp"
#include "TestFramework.hpp"

using qicad::Point2d;
using qicad::ProjectContext;
using namespace qicad::routing;

namespace {

    std::string uuid() {
        static int last = 0;
        return std::format("c0000000-0000-4000-8000-{:012}", ++last);
    }

    /// Clearances of 0.2, and vias 0.6 wide with holes 0.3 wide; with `limits`, as the project's file has them, and `rules`, as the board's rules file does.
    std::shared_ptr<const ProjectContext> project(const std::string& limits = "", const std::string& rules = "") {
        auto read = qicad::Project::parse(R"({"meta": {"filename": "p.kicad_pro", "version": 3}, "board": {"design_settings": {"rules": {)" + limits +
                                          R"(}}}, "net_settings": {"meta": {"version": 4}, "classes": [{"name": "Default", "clearance": 0.2, )"
                                          R"("track_width": 0.2, "via_diameter": 0.6, "via_drill": 0.3}]}})");
        REQUIRE(read);
        auto context = std::make_shared<ProjectContext>();
        context->project = std::make_unique<qicad::Project>(std::move(*read));
        context->environment.project = context->project.get();
        if (!rules.empty()) {
            auto parsed = qicad::CustomRules::parse("(version 1)\n" + rules);
            REQUIRE(parsed);
            context->rules = std::make_unique<qicad::CustomRules>(std::move(*parsed));
        }
        return context;
    }

    /// A 60 mm square board from (100, 100) with `items` on it.
    std::shared_ptr<const RoutedBoard> boardWith(const ProjectContext& context, const std::string& items) {
        auto board = qicad::Board::parse(
            "(kicad_pcb (version 20260206) (generator \"test\") (general (thickness 1.6))"
            "(layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (25 \"Edge.Cuts\" user))\n" +
            items + "(gr_rect (start 100 100) (end 160 160) (stroke (width 0.1) (type default)) (fill no) (layer \"Edge.Cuts\") (uuid \"" + uuid() + "\")))");
        REQUIRE(board);
        auto out = std::make_shared<RoutedBoard>();
        out->environment = context.boardEnvironment(*board);
        out->board = std::make_shared<const qicad::Board>(std::move(*board));
        return out;
    }

    /// Across the board at `y`, 0.2 wide.
    std::string track(double y, const std::string& net, const std::string& layer = "F.Cu") {
        return std::format("(segment (start 110 {}) (end 150 {}) (width 0.2) (layer \"{}\") (net \"{}\") (uuid \"{}\"))\n", y, y, layer, net, uuid());
    }

    std::string via(const Point2d& at, const std::string& net) {
        return std::format("(via (at {} {}) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"{}\") (uuid \"{}\"))\n", at.x(), at.y(), net, uuid());
    }

    /// Where vias aren't allowed: 10 square, from (120, 120).
    std::string keepout(const std::string& layer) {
        return "(zone (layer \"" + layer + "\") (uuid \"" + uuid() +
               "\") (hatch edge 0.5) (connect_pads (clearance 0)) (min_thickness 0.25) (keepout (tracks allowed) (vias not_allowed) (pads allowed) "
               "(copperpour allowed) (footprints allowed)) (fill (thermal_gap 0.5) (thermal_bridge_width 0.5)) "
               "(polygon (pts (xy 120 120) (xy 130 120) (xy 130 130) (xy 120 130))))\n";
    }

    /// An unplated slot and nothing else, in a footprint at (130, 130) that is turned by `turn`; `angle` is the pad's, the footprint's turn included.
    std::string slot(const std::string& size, double angle, double turn = 0, const std::string& layer = "F.Cu") {
        return std::format("(footprint \"S\" (layer \"{}\") (uuid \"{}\") (at 130 130 {}) (pad \"\" np_thru_hole oval (at 0 0 {}) (size {}) (drill oval {}) "
                           "(layers \"*.Cu\" \"*.Mask\") (uuid \"{}\")))\n",
                           layer, uuid(), turn, angle, size, size, uuid());
    }

    bool isSize(const std::optional<ViaSize>& size, double diameter, double drill) {
        return size && std::abs(size->diameter - diameter) < 1e-9 && std::abs(size->drill - drill) < 1e-9;
    }

}  // namespace

TEST_CASE("via room: a via keeps its clearance from copper of other nets, on any layer it passes") {
    const auto context = project();
    for (const std::string layer : {"F.Cu", "B.Cu"}) {
        const WireRouter router(context, boardWith(*context, track(130, "Other", layer)));
        // Half of it and of the track, and the clearance.
        CHECK(isSize(router.viaWithRoom("Own", {130, 130.602}), 0.6, 0.3));
        CHECK(!router.viaWithRoom("Own", {130, 130.598}));
        CHECK(!router.viaWithRoom("Own", {130, 130}));
        // On its own there is nothing to keep clear of; one of no net isn't on that of the track.
        CHECK(router.viaWithRoom("Other", {130, 130}));
        CHECK(!router.viaWithRoom("", {130, 130}));
    }
}

TEST_CASE("via room: a via of no net can be on what it starts from, and on nothing else") {
    const auto context = project();
    const WireRouter router(context, boardWith(*context, track(130, "") + track(140, "")));
    CHECK(!router.viaWithRoom("", {130, 130}));
    CHECK(router.viaWithRoom("", {130, 130}, qicad::board::ItemReference{0, std::nullopt}));
    CHECK(!router.viaWithRoom("", {130, 140}, qicad::board::ItemReference{0, std::nullopt}));
}

TEST_CASE("via room: holes are kept apart whatever their nets, those about to be made too") {
    const auto context = project();
    const WireRouter router(context, boardWith(*context, via({130, 130}, "Own")));
    CHECK(router.viaWithRoom("Own", {130, 130.552}));
    CHECK(!router.viaWithRoom("Own", {130, 130.548}));
    // Of another net it is the copper that keeps them further apart.
    CHECK(router.viaWithRoom("Other", {130, 130.802}));
    CHECK(!router.viaWithRoom("Other", {130, 130.798}));
    CHECK(router.viaWithRoom("Own", {140, 140}, std::nullopt, {{{140, 140.552}, 0.3}}));
    CHECK(!router.viaWithRoom("Own", {140, 140}, std::nullopt, {{{140, 140.548}, 0.3}}));
    // As the project has it.
    const auto wide = project(R"("min_hole_to_hole": 0.5)");
    const WireRouter further(wide, boardWith(*wide, via({130, 130}, "Own")));
    CHECK(further.viaWithRoom("Own", {130, 130.802}));
    CHECK(!further.viaWithRoom("Own", {130, 130.798}));
    CHECK(!further.viaWithRoom("Own", {140, 140}, std::nullopt, {{{140, 140.798}, 0.3}}));
}

TEST_CASE("via room: what a slot drills out is turned as its pad is") {
    const auto context = project();
    for (const std::string size : {"6 1", "1 6"}) {
        for (const double angle : {0.0, 30.0, 90.0, 135.0, 200.0}) {
            for (const double turn : {0.0, 45.0}) {
                for (const std::string layer : {"F.Cu", "B.Cu"}) {
                    const auto routed = boardWith(*context, slot(size, angle, turn, layer));
                    const auto holes = routed->board->drilledHoles();
                    REQUIRE(holes.size() == 1);
                    const auto expected = routed->board->holeShape(routed->board->items()[0], "F.Cu");
                    REQUIRE(expected);
                    const auto drilled = drillShape(holes[0]);
                    CHECK(std::abs(drilled.subtracted(*expected).signedArea()) < 1e-6);
                    CHECK(std::abs(expected->subtracted(drilled).signedArea()) < 1e-6);
                }
            }
        }
    }
}

TEST_CASE("via room: a via keeps clear of a slanted slot where it is, not where its mirror image would be") {
    const auto context = project();
    // Anticlockwise as displayed, so up to the right.
    const WireRouter router(context, boardWith(*context, slot("6 1", 30)));
    CHECK(!router.viaWithRoom("Own", {131.732, 129}));
    CHECK(!router.viaWithRoom("Own", {128.268, 131}));
    CHECK(router.viaWithRoom("Own", {131.732, 131}));
    CHECK(router.viaWithRoom("Own", {128.268, 129}));
}

TEST_CASE("via room: a via keeps clear of the far end of a long slot that is turned") {
    const auto context = project();
    const WireRouter router(context, boardWith(*context, slot("2 40", 90)));
    CHECK(!router.viaWithRoom("Own", {148, 130}));
    CHECK(!router.viaWithRoom("Own", {112, 130}));
    CHECK(router.viaWithRoom("Own", {148, 133}));
}

TEST_CASE("via room: a via keeps clear of the edge of the board") {
    const auto context = project(R"("min_copper_edge_clearance": 0.4)");
    const WireRouter router(context, boardWith(*context, ""));
    // The edge's line is 0.1 wide.
    CHECK(router.viaWithRoom("Own", {100.752, 130}));
    CHECK(!router.viaWithRoom("Own", {100.748, 130}));
}

TEST_CASE("via room: a via keeps out of where vias aren't allowed") {
    const auto context = project();
    for (const std::string layer : {"F.Cu", "B.Cu"}) {
        const WireRouter router(context, boardWith(*context, keepout(layer)));
        CHECK(!router.viaWithRoom("Own", {125, 125}));
        CHECK(!router.viaWithRoom("Own", {130.298, 125}));
        CHECK(router.viaWithRoom("Own", {130.302, 125}));
    }
    const auto ruled = project("", R"((rule none (condition "A.NetName == 'Own'") (constraint disallow via)))");
    const WireRouter router(ruled, boardWith(*ruled, ""));
    CHECK(!router.viaWithRoom("Own", {130, 130}));
    CHECK(router.viaWithRoom("Other", {130, 130}));
}

TEST_CASE("via room: a via is as big as its net class and the rules have it") {
    const auto sizeOf = [](const std::string& limits, const std::string& rules = "") {
        const auto context = project(limits, rules);
        return WireRouter(context, boardWith(*context, "")).viaWithRoom("Own", {130, 130});
    };
    CHECK(isSize(sizeOf(""), 0.6, 0.3));
    CHECK(isSize(sizeOf(R"("min_via_diameter": 0.8)"), 0.8, 0.3));
    CHECK(isSize(sizeOf(R"("min_through_hole_diameter": 0.4)"), 0.6, 0.4));
    CHECK(isSize(sizeOf(R"("min_via_annular_width": 0.25)"), 0.8, 0.3));
    CHECK(isSize(sizeOf("", "(rule big (constraint via_diameter (min 0.7mm) (opt 0.9mm)) (constraint hole_size (min 0.2mm) (opt 0.5mm)))"), 0.9, 0.5));
    // One that has to be bigger needs more room.
    const auto context = project(R"("min_via_diameter": 0.8)");
    const WireRouter router(context, boardWith(*context, track(130, "Other")));
    CHECK(router.viaWithRoom("Own", {130, 130.702}));
    CHECK(!router.viaWithRoom("Own", {130, 130.698}));
}

TEST_CASE("via room: the vias for a bus have room where each would by itself, near and far") {
    const auto context = project();
    const WireRouter router(context, boardWith(*context, track(130, "A") + track(134, "Other", "B.Cu") + via({140, 125}, "B") + keepout("F.Cu")));
    const std::vector<std::string> nets{"A", "B"};
    const auto vias = router.viasFor(nets, {130, 130});
    REQUIRE(vias.size() == nets.size());
    int count = 0, differing = 0;
    for (std::size_t i = 0; i < nets.size(); ++i) {
        CHECK_EQ(vias[i].net, nets[i]);
        CHECK(isSize(ViaSize{vias[i].diameter, vias[i].drill}, 0.6, 0.3));
        // Those by the edges are further off than was worked out at once.
        for (const double x : {100.5, 112.0, 125.0, 135.0, 139.7, 159.0}) {
            for (const double y : {100.5, 125.0, 129.6, 130.0, 133.5, 159.0}) {
                const bool alone = router.viaWithRoom(nets[i], {x, y}).has_value();
                count += alone;
                differing += vias[i].hasRoom({x, y}) != alone;
            }
        }
    }
    CHECK_EQ(differing, 0);
    CHECK(count > 0 && count < 72);
    // Only what is of its net joins the layers there.
    CHECK(vias[1].isJoined({140, 125}));
    CHECK(!vias[0].isJoined({140, 125}));
    CHECK(!vias[0].isJoined({130, 130}));
}

TEST_CASE("via room: items that are left out are in no way") {
    const auto context = project();
    const auto board = boardWith(*context, via({130, 130}, "Own") + track(131, "Other"));
    const ViaTrial trial(*board, *context, {throughVia(*context, "Own", {130, 130})});
    REQUIRE(trial.isValid());
    const qicad::geo::Box2d region{{129, 129}, {131, 131}};
    CHECK(!trial.room(0, trial.size(0), region).at({130, 130.2}));
    const auto room = trial.room(0, trial.size(0), region, std::nullopt, {0});
    CHECK(room.at({130, 130.2}));
    CHECK(!room.at({130, 130.5}));
    REQUIRE(trial.clearance(0, "F.Cu"));
    CHECK(std::abs(*trial.clearance(0, "F.Cu") - 0.2) < 1e-9);
}
