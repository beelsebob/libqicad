/// @file
/// The default prototype graphics and styles of Stylesheet.
#include "QiCad/Stylesheet.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <initializer_list>
#include <string>

#include "QiCad/Worksheet/Items.hpp"

namespace qicad {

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

        // The worksheet: the format's built-in standard layout.  Margins of
        // 10 mm, 1.5 mm text, 0.15 mm lines and text strokes; an outer frame
        // round the usable page and an inner one 2 mm inside it, the band
        // between ticked every 50 mm and labelled 1, 2, ... across and A, B,
        // ... down; and the title block in the bottom-right corner.
        worksheet.generator = Generator::currentLibQiCad;
        worksheet.setup.textSize = Vector2d(1.5, 1.5);
        worksheet.setup.lineWidth = 0.15;
        worksheet.setup.textLineWidth = 0.15;
        auto& sheetItems = worksheet.items;
        const auto rectangle = [&](Point2d from, Point2d to, Anchor anchor, Anchor endAnchor) {
            sheetItems.emplace_back(sheetGeometry(Rectangle{geo::Box2d{from, to}, std::nullopt}, anchor, endAnchor));
        };
        const auto rule = [&](Point2d from, Point2d to, Anchor anchor, std::int64_t repeat = 1, double incrementX = 0.0, double incrementY = 0.0) {
            auto item = sheetGeometry(Line{geo::Line2d{from, to}, std::nullopt}, anchor, anchor);
            if (repeat > 1) {
                item.repeat = repeat;
                item.incrementX = incrementX;
                item.incrementY = incrementY;
            }
            sheetItems.emplace_back(std::move(item));
        };
        rectangle(Point2d(0, 0), Point2d(0, 0), Anchor::LeftTop, Anchor::RightBottom);
        rectangle(Point2d(2, 2), Point2d(2, 2), Anchor::LeftTop, Anchor::RightBottom);
        // Ticks across the band every 50 mm from the left or top margin.
        rule(Point2d(50, 0), Point2d(50, 2), Anchor::LeftTop, 30, 50.0, 0.0);
        rule(Point2d(50, 0), Point2d(50, 2), Anchor::LeftBottom, 30, 50.0, 0.0);
        rule(Point2d(0, 50), Point2d(2, 50), Anchor::LeftTop, 30, 0.0, 50.0);
        rule(Point2d(0, 50), Point2d(2, 50), Anchor::RightTop, 30, 0.0, 50.0);
        // Their labels, centred in the band at 25 mm and then every 50 mm.
        const auto band = [&](std::string first, Point2d at, Anchor anchor, double incrementX, double incrementY) {
            worksheet::TextItem item = sheetText(std::move(first), at.x(), at.y(), 1.3);
            item.anchor = anchor;
            item.text.justification = Justification{HorizontalJustification::Center, VerticalJustification::Center};
            item.repeat = 100;
            item.incrementX = incrementX;
            item.incrementY = incrementY;
            item.incrementLabel = 1;
            sheetItems.emplace_back(std::move(item));
        };
        band("1", Point2d(25, 1), Anchor::LeftTop, 50.0, 0.0);
        band("1", Point2d(25, 1), Anchor::LeftBottom, 50.0, 0.0);
        band("A", Point2d(1, 25), Anchor::LeftTop, 0.0, 50.0);
        band("A", Point2d(1, 25), Anchor::RightTop, 0.0, 50.0);
        // The title block, from the usable page's bottom-right corner.
        rectangle(Point2d(110, 34), Point2d(2, 2), Anchor::RightBottom, Anchor::RightBottom);
        for (const double y : {5.5, 8.5, 12.5, 18.5}) {
            rule(Point2d(110, y), Point2d(2, y), Anchor::RightBottom);
        }
        rule(Point2d(90, 8.5), Point2d(90, 5.5), Anchor::RightBottom);
        rule(Point2d(26, 8.5), Point2d(26, 2), Anchor::RightBottom);
        const auto field = [&](std::string text, double x, double y, bool bold = false, double size = 1.5, bool italic = false) {
            worksheet::TextItem item = sheetText(std::move(text), x, y, size);
            if (bold) {
                item.text.font.bold = true;
            }
            if (italic) {
                item.text.font.italic = true;
            }
            sheetItems.emplace_back(std::move(item));
        };
        field("Date: ${ISSUE_DATE}", 87, 6.9);
        field("${KICAD_VERSION}", 109, 4.1);
        field("Rev: ${REVISION}", 24, 6.9, true);
        field("Size: ${PAPER}", 109, 6.9);
        field("Id: ${#}/${##}", 24, 4.1);
        field("Title: ${TITLE}", 109, 10.7, true, 2.0, true);
        field("File: ${FILENAME}", 109, 14.3);
        field("Sheet: ${SHEETPATH}", 109, 17);
        field("${COMPANY}", 109, 20, true);
        for (int i = 0; i < 4; ++i) {
            field("${COMMENT" + std::to_string(i + 1) + "}", 109, 23.0 + 3.0 * i);
        }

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
        pcb.ratsNest = style(Color4f(235, 240, 255, 0.7f), 0.1, FillType::None);
        pcb.vacuum = pcb.background;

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
        sch.busJunction = ink(Color4f(20, 60, 170, 1.0f), 0.0);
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
        sch.vacuum = sch.background;
    }

    BoardMaterials::BoardMaterials() {
        // Our own choices: the formats describe no materials.
        const auto pbr = [](Color4f albedo, double roughness, double metallic) {
            PbrAppearance out;
            out.albedo = albedo;
            out.roughness = roughness;
            out.metallic = metallic;
            return out;
        };
        const auto material = [](PbrAppearance appearance, bool stackupColour, std::optional<std::string> name, std::optional<double> density,
                                 std::optional<double> thickness) {
            Material3d out;
            out.appearance = std::move(appearance);
            out.stackupColour = stackupColour;
            out.material = std::move(name);
            out.density = density;
            out.thickness = thickness;
            return out;
        };
        substrate = material(pbr(Color4f(194, 178, 128, 1.0f), 0.7, 0.0), true, "FR-4", 1.85, std::nullopt);
        prepreg = material(pbr(Color4f(200, 185, 138, 1.0f), 0.7, 0.0), true, "FR-4 prepreg", 1.85, std::nullopt);
        copper = material(pbr(Color4f(184, 115, 51, 1.0f), 0.25, 1.0), false, "Copper", 8.96, std::nullopt);
        viaFill = material(pbr(Color4f(64, 64, 64, 1.0f), 0.6, 0.0), false, "Epoxy", 1.5, std::nullopt);
        maskFront = material(pbr(Color4f(20, 100, 40, 0.9f), 0.35, 0.0), true, "Solder mask", 1.5, std::nullopt);
        maskBack = maskFront;
        copperSurface = material(pbr(Color4f(230, 195, 92, 1.0f), 0.2, 1.0), false, std::nullopt, std::nullopt, 0.005);
        solder = material(pbr(Color4f(192, 192, 192, 1.0f), 0.4, 1.0), false, "SAC305", 7.38, 0.12);
        silkscreen = material(pbr(Color4f(240, 240, 240, 1.0f), 0.8, 0.0), true, "Epoxy ink", 1.5, 0.015);
        // Each surface's detail, kept subtle, and the size it repeats at: a
        // power of two of its features across.
        const auto surface = [](Material3d& out, SurfaceTexture::Pattern pattern, double featureSize, double bumpHeight, double roughnessVariation,
                                double textureSize) {
            out.surface = SurfaceTexture{pattern, featureSize, bumpHeight, roughnessVariation};
            out.textureSize = textureSize;
        };
        using enum SurfaceTexture::Pattern;
        surface(substrate, Weave, 0.5, 0.003, 0.05, 8.0);
        surface(prepreg, Weave, 0.5, 0.003, 0.05, 8.0);
        surface(copper, Noise, 0.03, 0.0003, 0.04, 0.96);
        surface(viaFill, Noise, 0.05, 0.0005, 0.05, 1.6);
        surface(maskFront, Noise, 0.25, 0.0015, 0.03, 8.0);
        maskBack = maskFront;
        surface(copperSurface, Noise, 0.02, 0.0002, 0.03, 0.64);
        surface(solder, Noise, 0.1, 0.001, 0.04, 3.2);
        surface(silkscreen, Noise, 0.04, 0.001, 0.06, 1.28);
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

    namespace schematic {
        std::span<const KiCadQuirk> allKiCadQuirks() noexcept {
            static constexpr std::array quirks = {KiCadQuirk::VisibleHiddenLabels};
            return quirks;
        }

        std::string_view to_string(KiCadQuirk quirk) noexcept {
            switch (quirk) {
                case KiCadQuirk::VisibleHiddenLabels:
                    return "visible-hidden-labels";
            }
            return {};
        }

        std::optional<KiCadQuirk> kicadQuirk(std::string_view name) noexcept {
            for (const KiCadQuirk quirk : allKiCadQuirks()) {
                if (to_string(quirk) == name) {
                    return quirk;
                }
            }
            return std::nullopt;
        }
    }  // namespace schematic

}  // namespace qicad
