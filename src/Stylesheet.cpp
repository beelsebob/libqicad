// The default prototype graphics of Stylesheet.
#include "KiCad/Stylesheet.hpp"

#include <initializer_list>

namespace kicad {

    namespace {

        Stroke strokeOf(double width) {
            Stroke stroke;
            stroke.width = width;
            return stroke;
        }

        schematic::GraphicItem line(const Point2d& start, const Point2d& end, double width) {
            schematic::GraphicItem item;
            item.shape = geometry::BRep2d{{{{geometry::Line2d{start, end}}}}};
            item.stroke = strokeOf(width);
            return item;
        }

        /// The closed outline through `corners`.
        schematic::GraphicItem outline(std::initializer_list<Point2d> corners, double width) {
            geometry::BRep2d::Loop loop;
            for (auto a = corners.begin(); a != corners.end(); ++a) {
                const auto b = a + 1 == corners.end() ? corners.begin() : a + 1;
                loop.edges.emplace_back(geometry::Line2d{*a, *b});
            }
            schematic::GraphicItem item;
            item.shape = geometry::BRep2d{{loop}};
            item.stroke = strokeOf(width);
            return item;
        }

    }  // namespace

    Stylesheet::Stylesheet() {
        constexpr double half = 0.6;
        constexpr double noConnectWidth = 0.15;
        noConnect = {line({-half, -half}, {half, half}, noConnectWidth), line({-half, half}, {half, -half}, noConnectWidth)};

        constexpr double pinWidth = 0.1;
        using schematic::LabelShape;
        sheetPins[LabelShape::Input] = {outline({{0.0, 0.0}, {0.5, -0.5}, {1.0, -0.5}, {1.0, 0.5}, {0.5, 0.5}}, pinWidth)};
        sheetPins[LabelShape::Output] = {outline({{0.0, -0.5}, {0.5, -0.5}, {1.0, 0.0}, {0.5, 0.5}, {0.0, 0.5}}, pinWidth)};
        sheetPins[LabelShape::Bidirectional] = {outline({{0.0, 0.0}, {0.5, -0.5}, {1.0, 0.0}, {0.5, 0.5}}, pinWidth)};
        sheetPins[LabelShape::TriState] = sheetPins[LabelShape::Bidirectional];
        sheetPins[LabelShape::Passive] = {outline({{0.0, -0.5}, {1.0, -0.5}, {1.0, 0.5}, {0.0, 0.5}}, pinWidth)};
    }

}  // namespace kicad
