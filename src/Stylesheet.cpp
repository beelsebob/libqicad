// The default prototype graphics and styles of Stylesheet.
#include "KiCad/Stylesheet.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <initializer_list>
#include <string>

#include "KiCad/Worksheet/Items.hpp"

namespace kicad {

    namespace {

        Stroke strokeOf(double width) {
            Stroke stroke;
            stroke.width = width;
            return stroke;
        }

        schematic::ShapeItem line(const Point2d& start, const Point2d& end, double width) {
            schematic::ShapeItem item;
            item.shape = geo::BRep2d{{{{geo::Line2d{start, end}}}}};
            item.stroke = strokeOf(width);
            return item;
        }

        /// The closed outline through `corners`.
        schematic::ShapeItem outline(std::initializer_list<Point2d> corners, double width) {
            geo::BRep2d::Loop loop;
            for (auto a = corners.begin(); a != corners.end(); ++a) {
                const auto b = a + 1 == corners.end() ? corners.begin() : a + 1;
                loop.edges.emplace_back(geo::Line2d{*a, *b});
            }
            schematic::ShapeItem item;
            item.shape = geo::BRep2d{{loop}};
            item.stroke = strokeOf(width);
            return item;
        }

        using board::FillType;

        ItemStyle style(Color4f color, double strokeWidth, FillType fill) {
            return {color, strokeWidth, fill};
        }

        /// The colour of `hue` (degrees), `saturation` and `value` (0 to 1).
        Color4f hsv(float hue, float saturation, float value, float a = 1.0f) {
            const auto channel = [&](float n) {
                const float k = std::fmod(n + hue / 60.0f, 6.0f);
                const float t = std::clamp(std::min(k, 4.0f - k), 0.0f, 1.0f);
                return 255.0f * value * (1.0f - saturation * t);
            };
            return Color4f(channel(5.0f), channel(3.0f), channel(1.0f), a);
        }

        using worksheet::Anchor;

        /// A worksheet line or rectangle from `start` to `end`, each measured
        /// from the bottom-right corner unless anchored elsewhere.
        worksheet::GeometryItem sheetGeometry(worksheet::Geometry geometry, Anchor anchor = Anchor::RightBottom,
                                              Anchor endAnchor = Anchor::RightBottom) {
            worksheet::GeometryItem item;
            item.geometry = std::move(geometry);
            item.anchor = anchor;
            item.endAnchor = endAnchor;
            return item;
        }

        /// Left-justified worksheet text at (`x`, `y`) from the bottom-right corner.
        worksheet::TextItem sheetText(std::string text, double x, double y, double height) {
            worksheet::TextItem item;
            item.text.text = std::move(text);
            item.text.font.height = height;
            item.text.font.width = height;
            item.placement = geo::RigidTransform(Point2d(x, y));
            return item;
        }

    }  // namespace

    Stylesheet::Stylesheet() {
        constexpr double half = 0.6;
        constexpr double noConnectWidth = 0.15;
        schematic.noConnect = {line({-half, -half}, {half, half}, noConnectWidth), line({-half, half}, {half, -half}, noConnectWidth)};

        constexpr double pinWidth = 0.1;
        using schematic::LabelShape;
        schematic.sheetPins[LabelShape::Input] = {outline({{0.0, 0.0}, {0.5, -0.5}, {1.0, -0.5}, {1.0, 0.5}, {0.5, 0.5}}, pinWidth)};
        schematic.sheetPins[LabelShape::Output] = {outline({{0.0, -0.5}, {0.5, -0.5}, {1.0, 0.0}, {0.5, 0.5}, {0.0, 0.5}}, pinWidth)};
        schematic.sheetPins[LabelShape::Bidirectional] = {outline({{0.0, 0.0}, {0.5, -0.5}, {1.0, 0.0}, {0.5, 0.5}}, pinWidth)};
        schematic.sheetPins[LabelShape::TriState] = schematic.sheetPins[LabelShape::Bidirectional];
        schematic.sheetPins[LabelShape::Passive] = {outline({{0.0, -0.5}, {1.0, -0.5}, {1.0, 0.5}, {0.0, 0.5}}, pinWidth)};

        const auto stroke = [](const Point2d& start, const Point2d& end) { return geo::BRep2d{{{{geo::Line2d{start, end}}}}}; };
        pcb.dnpMarker = {stroke({-0.5, -0.5}, {0.5, 0.5}), stroke({-0.5, 0.5}, {0.5, -0.5})};

        // The worksheet: a border round the usable page, and a 110 mm by
        // 32 mm title block in its bottom-right corner, its title on a 12 mm
        // row and the rest in two columns of two 10 mm rows below it.
        worksheet.generator = Generator::currentLibKiCadRw;
        auto& sheetItems = worksheet.items;
        sheetItems.emplace_back(sheetGeometry(Rectangle{geo::Box2d{Point2d(0, 0), Point2d(0, 0)}, std::nullopt}, Anchor::LeftTop));
        sheetItems.emplace_back(sheetGeometry(Rectangle{geo::Box2d{Point2d(110, 32), Point2d(0, 0)}, std::nullopt}));
        sheetItems.emplace_back(sheetGeometry(Line{geo::Line2d{Point2d(110, 20), Point2d(0, 20)}, std::nullopt}));
        sheetItems.emplace_back(sheetGeometry(Line{geo::Line2d{Point2d(110, 10), Point2d(0, 10)}, std::nullopt}));
        sheetItems.emplace_back(sheetGeometry(Line{geo::Line2d{Point2d(55, 20), Point2d(55, 0)}, std::nullopt}));
        sheetItems.emplace_back(sheetText("${TITLE}", 108, 26, 3.0));
        sheetItems.emplace_back(sheetText("${COMPANY}", 108, 15, 1.8));
        sheetItems.emplace_back(sheetText("Rev: ${REVISION}", 53, 15, 1.8));
        sheetItems.emplace_back(sheetText("Date: ${ISSUE_DATE}", 108, 5, 1.8));
        sheetItems.emplace_back(sheetText("Sheet ${#} of ${##}", 53, 5, 1.8));

        // Layers.  Copper: the outer layers a warm and a cool hue, the inner
        // ones spread around the wheel between them so neighbours differ.
        const auto layer = [&](const std::string& name, Color4f color) { pcb.layers[name] = style(color, 0.0, FillType::None); };
        layer("F.Cu", Color4f(230, 70, 60, 1.0f));
        layer("B.Cu", Color4f(60, 120, 230, 1.0f));
        constexpr int innerCount = 30;
        for (int i = 1; i <= innerCount; ++i) {
            layer(std::format("In{}.Cu", i), hsv(std::fmod(40.0f + 137.5f * static_cast<float>(i - 1), 360.0f), 0.6f, 0.85f));
        }
        // Technical layers: front a lighter shade than back of one family.
        layer("F.SilkS", Color4f(240, 240, 220, 1.0f));
        layer("B.SilkS", Color4f(190, 170, 230, 1.0f));
        layer("F.Mask", Color4f(170, 60, 170, 0.4f));
        layer("B.Mask", Color4f(60, 160, 160, 0.4f));
        layer("F.Paste", Color4f(200, 200, 200, 0.6f));
        layer("B.Paste", Color4f(140, 140, 160, 0.6f));
        layer("F.Adhes", Color4f(150, 110, 220, 1.0f));
        layer("B.Adhes", Color4f(110, 80, 170, 1.0f));
        layer("F.CrtYd", Color4f(250, 250, 250, 1.0f));
        layer("B.CrtYd", Color4f(40, 210, 210, 1.0f));
        layer("F.Fab", Color4f(190, 190, 120, 1.0f));
        layer("B.Fab", Color4f(90, 100, 180, 1.0f));
        layer("Edge.Cuts", Color4f(240, 220, 40, 1.0f));
        layer("Margin", Color4f(220, 60, 220, 1.0f));
        layer("Dwgs.User", Color4f(200, 200, 200, 1.0f));
        layer("Cmts.User", Color4f(100, 140, 220, 1.0f));
        layer("Eco1.User", Color4f(90, 200, 90, 1.0f));
        layer("Eco2.User", Color4f(200, 180, 60, 1.0f));
        constexpr int userCount = 45;
        for (int i = 1; i <= userCount; ++i) {
            layer(std::format("User.{}", i), hsv(std::fmod(200.0f + 137.5f * static_cast<float>(i - 1), 360.0f), 0.35f, 0.75f));
        }
        pcb.otherLayer = style(Color4f(160, 160, 160, 1.0f), 0.0, FillType::None);

        pcb.background = style(Color4f(20, 22, 28, 1.0f), 0.0, FillType::Solid);
        pcb.boardArea = style(Color4f(30, 36, 32, 1.0f), 0.0, FillType::Solid);
        pcb.courtyardOverlap = style(Color4f(255, 40, 120, 0.35f), 0.0, FillType::Solid);
        pcb.lockedShadow = style(Color4f(255, 255, 255, 0.15f), 0.0, FillType::Solid);
        pcb.nonPlatedHole = style(Color4f(230, 230, 60, 1.0f), 0.0, FillType::Solid);
        pcb.via = style(Color4f(210, 210, 210, 1.0f), 0.0, FillType::Solid);

        pcb.drcError = style(Color4f(255, 30, 30, 0.85f), 0.2, FillType::None);
        pcb.drcWarning = style(Color4f(255, 170, 0, 0.85f), 0.2, FillType::None);
        pcb.drcExclusion = style(Color4f(120, 220, 120, 0.85f), 0.2, FillType::None);
        pcb.worksheetLines = style(Color4f(150, 60, 60, 1.0f), 0.15, FillType::None);
        pcb.pageBorder = style(Color4f(110, 110, 110, 1.0f), 0.1, FillType::None);
        pcb.grid = style(Color4f(110, 110, 120, 0.5f), 0.05, FillType::None);
        pcb.gridAxes = style(Color4f(200, 200, 210, 0.8f), 0.1, FillType::None);
        pcb.padName = style(Color4f(255, 255, 255, 1.0f), 0.1, FillType::None);
        pcb.trackNetName = style(Color4f(255, 255, 255, 0.8f), 0.1, FillType::None);
        pcb.viaNetName = style(Color4f(0, 0, 0, 1.0f), 0.1, FillType::None);
        pcb.dnp = style(Color4f(220, 50, 50, 0.8f), 0.3, FillType::None);

        // Schematics: dark ink on pale paper.  Connections green (buses a
        // darker blue), labels a hue for each kind, symbols' outlines a deep
        // red over a pale yellow body, sheets a purple over a pale one.
        const auto ink = [](Color4f color, double strokeWidth) { return style(color, strokeWidth, FillType::None); };
        auto& sch = schematic;
        sch.background = ink(Color4f(250, 249, 244, 1.0f), 0.0);
        sch.worksheetLines = ink(Color4f(140, 50, 50, 1.0f), 0.15);
        sch.pageBorder = ink(Color4f(150, 150, 150, 1.0f), 0.1);
        sch.grid = ink(Color4f(180, 180, 180, 0.6f), 0.05);

        sch.wire = ink(Color4f(20, 130, 40, 1.0f), 0.15);
        sch.bus = ink(Color4f(20, 60, 170, 1.0f), 0.3);
        sch.busEntry = ink(Color4f(20, 60, 170, 1.0f), 0.15);
        sch.junction = ink(Color4f(20, 130, 40, 1.0f), 0.0);
        sch.noConnectFlag = ink(Color4f(40, 40, 200, 1.0f), 0.15);

        sch.text = ink(Color4f(30, 30, 110, 1.0f), 0.15);
        sch.localLabel = ink(Color4f(20, 20, 20, 1.0f), 0.15);
        sch.globalLabel = ink(Color4f(150, 30, 30, 1.0f), 0.15);
        sch.hierarchicalLabel = ink(Color4f(120, 90, 0, 1.0f), 0.15);
        sch.directiveLabel = ink(Color4f(170, 40, 140, 1.0f), 0.15);

        sch.bodyOutline = ink(Color4f(130, 20, 20, 1.0f), 0.25);
        sch.bodyFill = ink(Color4f(255, 250, 200, 1.0f), 0.0);
        sch.pin = ink(Color4f(130, 20, 20, 1.0f), 0.15);
        sch.pinName = ink(Color4f(20, 100, 110, 1.0f), 0.15);
        sch.pinNumber = ink(Color4f(150, 40, 40, 1.0f), 0.15);
        sch.reference = ink(Color4f(20, 110, 130, 1.0f), 0.15);
        sch.value = ink(Color4f(20, 110, 130, 1.0f), 0.15);
        sch.field = ink(Color4f(110, 30, 110, 1.0f), 0.15);
        sch.hiddenItem = ink(Color4f(150, 150, 150, 1.0f), 0.15);

        sch.sheetBorder = ink(Color4f(120, 30, 150, 1.0f), 0.15);
        sch.sheetFill = ink(Color4f(250, 245, 255, 1.0f), 0.0);
        sch.sheetName = ink(Color4f(20, 110, 130, 1.0f), 0.15);
        sch.sheetFileName = ink(Color4f(120, 90, 0, 1.0f), 0.15);
        sch.sheetField = ink(Color4f(110, 30, 110, 1.0f), 0.15);
        sch.sheetPin = ink(Color4f(150, 30, 30, 1.0f), 0.15);

        sch.notes = ink(Color4f(30, 30, 110, 1.0f), 0.15);
        sch.ruleArea = ink(Color4f(200, 100, 0, 1.0f), 0.15);
        sch.dnp = ink(Color4f(220, 50, 50, 0.8f), 0.3);
        sch.ercError = ink(Color4f(230, 20, 20, 0.85f), 0.2);
        sch.ercWarning = ink(Color4f(240, 150, 0, 0.85f), 0.2);
        sch.ercExclusion = ink(Color4f(60, 170, 60, 0.85f), 0.2);
    }

    const ItemStyle& BoardStyles::layerStyle(const std::string& layer) const {
        const auto found = layers.find(layer);
        return found == layers.end() ? otherLayer : found->second;
    }

    Color4f SchematicStyles::colour(const std::optional<Color4f>& own, const ItemStyle& kind) const {
        if (own && drawing.itemColours && *own != Color4f(0, 0, 0, 0.0f)) {
            return *own;
        }
        return kind.color;
    }

}  // namespace kicad
