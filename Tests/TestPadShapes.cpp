#include <cmath>
#include <numbers>
#include <utility>

#include "KiCad/KiCad.hpp"
#include "TestFramework.hpp"

using kicad::Point2d;
using kicad::Vector2d;
using kicad::board::Pad;
using kicad::board::PadShape;
using kicad::geometry::Angled;
using kicad::geometry::RigidTransform;

namespace {

    bool near(double a, double b, double tolerance = 1e-9) {
        return std::abs(a - b) < tolerance;
    }

    Pad padOf(PadShape shape, Vector2d size) {
        Pad pad;
        pad.shape = shape;
        pad.size = size;
        pad.layers = {"F.Cu"};
        return pad;
    }

    kicad::Footprint holding(const Pad& pad) {
        kicad::board::FootprintContent content;
        content.items = {pad};
        return kicad::Footprint{std::move(content)};
    }

    const Pad& padIn(const kicad::Footprint& footprint) {
        return std::get<Pad>(footprint.items().at(0));
    }

    /// The area of `pad` as Pad::hitTest finds it, counting the points of a
    /// grid.
    double sampledArea(const Pad& pad, double extent) {
        kicad::Environment environment;
        environment.useSystemFonts = false;
        constexpr int steps = 800;
        const double step = 2.0 * extent / steps;
        int inside = 0;
        for (int i = 0; i < steps; ++i) {
            for (int j = 0; j < steps; ++j) {
                inside += pad.hitTest(environment, {-extent + (i + 0.5) * step, -extent + (j + 0.5) * step}) ? 1 : 0;
            }
        }
        return inside * step * step;
    }

}  // namespace

TEST_CASE("Pad outlines enclose the shapes their members describe") {
    const double pi = std::numbers::pi;
    struct Case {
        Pad pad;
        double area;
    };
    Pad roundrect = padOf(PadShape::RoundRectangle, {2.0, 1.0});
    roundrect.roundrectRratio = 0.25;
    Pad chamfered = padOf(PadShape::Rectangle, {2.0, 1.0});
    chamfered.chamferRatio = 0.5;
    chamfered.chamfer = kicad::board::ChamferCorners{.topLeft = true, .bottomRight = true};
    Pad trapezoid = padOf(PadShape::Trapezoid, {2.0, 1.0});
    trapezoid.rectangleDelta = Vector2d{0.0, 0.4};
    const Case cases[] = {
        {padOf(PadShape::Rectangle, {2.0, 1.0}), 2.0},
        {padOf(PadShape::Circle, {2.0, 2.0}), pi},
        {padOf(PadShape::Oval, {2.0, 1.0}), 1.0 + pi / 4.0},
        {roundrect, 2.0 - (4.0 - pi) * 0.0625},
        {chamfered, 2.0 - 0.25},
        {trapezoid, 2.0},
    };
    for (const auto& [pad, area] : cases) {
        const auto footprint = holding(pad);
        const auto outline = footprint.brep(padIn(footprint), "F.Cu");
        REQUIRE_OK(outline);
        CHECK(outline->closed(1e-9));
        CHECK(near(outline->signedArea(), area));
    }
}

TEST_CASE("Pad outlines of corners both rounded and chamfered agree with hit testing") {
    for (const double chamfer : {0.05, 0.1, 0.2, 0.3, 0.5}) {
        Pad pad = padOf(PadShape::RoundRectangle, {2.0, 1.0});
        pad.roundrectRratio = 0.4;
        pad.chamferRatio = chamfer;
        pad.chamfer = kicad::board::ChamferCorners{.topLeft = true, .topRight = true, .bottomLeft = true, .bottomRight = true};
        const auto footprint = holding(pad);
        const auto outline = footprint.brep(padIn(footprint), "F.Cu");
        REQUIRE_OK(outline);
        CHECK(outline->closed(1e-9));
        CHECK(near(outline->signedArea(), sampledArea(pad, 1.1), 1e-2));
    }
}

TEST_CASE("Pad outlines are placed in the footprint and on the board") {
    Pad pad = padOf(PadShape::Rectangle, {2.0, 1.0});
    pad.at = RigidTransform{{3.0, 0.0}, std::nullopt};
    const auto footprint = holding(pad);
    const auto local = footprint.brep(padIn(footprint), "F.Cu");
    REQUIRE_OK(local);
    const auto localBox = local->boundingBox();
    CHECK(near(localBox.start.x(), 2.0));
    CHECK(near(localBox.end.y(), 0.5));

    kicad::board::FootprintInstanceItem instance;
    instance.footprint.items = {pad};
    instance.transform = kicad::board::FootprintTransform{.translate = {100.0, 50.0}, .rotate = Angled::degrees(90.0)};
    kicad::board::Content content;
    content.items = {instance};
    const kicad::Board board{std::move(content)};
    const auto& placed = std::get<Pad>(std::get<kicad::board::FootprintInstanceItem>(board.items().at(0)).footprint.items.at(0));
    const auto onBoard = board.brep(placed, "F.Cu");
    REQUIRE_OK(onBoard);
    const auto box = onBoard->boundingBox();
    CHECK(near(box.start.x(), 99.5));
    CHECK(near(box.start.y(), 52.0));
    CHECK(near(box.end.x(), 100.5));
    CHECK(near(box.end.y(), 54.0));
    CHECK(near(onBoard->signedArea(), 2.0));

    CHECK(!board.brep(pad, "F.Cu"));  // a copy, not the board's own
    CHECK(!footprint.brep(pad, "F.Cu"));
}

TEST_CASE("Custom pad outlines take filled primitives and refuse stroked ones") {
    Pad pad = padOf(PadShape::Custom, {0.5, 0.5});
    kicad::board::GraphicItem circle;
    circle.shape = kicad::board::GraphicShape::Circle;
    circle.center = Point2d{2.0, 0.0};
    circle.end = Point2d{3.0, 0.0};
    circle.fill.emplace().type = kicad::board::FillType::Yes;
    kicad::board::GraphicItem triangle;
    triangle.shape = kicad::board::GraphicShape::Polygon;
    triangle.points = {Point2d{0.0, 0.0}, Point2d{0.0, -1.0}, Point2d{-1.0, 0.0}};  // turning the other way
    triangle.fill = circle.fill;
    pad.primitives = {circle, triangle};
    auto footprint = holding(pad);
    const auto outline = footprint.brep(padIn(footprint), "F.Cu");
    REQUIRE_OK(outline);
    CHECK(outline->loops.size() == 3);
    CHECK(near(outline->signedArea(), 0.25 + std::numbers::pi + 0.5));

    triangle.stroke.emplace().width = 0.1;
    pad.primitives = {triangle};
    footprint = holding(pad);
    CHECK(!footprint.brep(padIn(footprint), "F.Cu"));
}

TEST_CASE("Pad outlines are taken from the padstack layer") {
    Pad pad = padOf(PadShape::Rectangle, {2.0, 1.0});
    pad.layers = {"*.Cu", "*.Mask"};
    kicad::board::PadstackLayer inner;
    inner.name = "Inner";
    inner.shape = PadShape::Circle;
    inner.size = Vector2d{1.0, 1.0};
    kicad::board::PadstackLayer back;
    back.name = "B.Cu";
    back.size = Vector2d{4.0, 1.0};
    back.offset = Point2d{1.0, 0.0};
    pad.padstack = kicad::board::Padstack{};
    pad.padstack->mode = kicad::board::PadstackMode::FrontInnerBack;
    pad.padstack->layers = {inner, back};
    const auto footprint = holding(pad);
    const auto area = [&](const std::string& layer) {
        const auto outline = footprint.brep(padIn(footprint), layer);
        return outline ? outline->signedArea() : -1.0;
    };
    CHECK(near(area("F.Cu"), 2.0));
    CHECK(near(area("F.Mask"), 2.0));
    CHECK(near(area("In2.Cu"), std::numbers::pi / 4.0));
    CHECK(near(area("B.Cu"), 4.0));
    const auto backBox = footprint.brep(padIn(footprint), "B.Cu")->boundingBox();
    CHECK(near(backBox.start.x(), -1.0));
    CHECK(near(backBox.end.x(), 3.0));
    CHECK(!footprint.brep(padIn(footprint), "F.SilkS"));

    pad.layers = {"F&B.Cu"};
    pad.padstack->mode = kicad::board::PadstackMode::Normal;
    const auto normal = holding(pad);
    CHECK(near(normal.brep(padIn(normal), "B.Cu")->signedArea(), 2.0));
    CHECK(!normal.brep(padIn(normal), "In1.Cu"));
}
