/// @file
/// Internal: where a placed footprint puts its children on the board and how it
/// scales them, shared by copper shapes and the items' toBoardSpace().
#pragma once

#include <cmath>
#include <optional>

#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Geometry/SimilarityTransform.hpp"
#include "QiCad/Indirect.hpp"

namespace qicad::detail {

    /// Sets what ParentedItem::parent() gives.
    struct ParentAccess {
        /// Make `parent` the parent of everything in `content`'s items.
        static void setParent(board::FootprintContent& content, const board::FootprintInstanceItem* parent) noexcept;
    };

    /// Where `footprint` is drawn, a scale of it that is not finite and positive
    /// standing as 1.
    [[nodiscard]] inline geo::SimilarityTransform footprintPlacement(const board::FootprintInstanceItem& footprint) {
        geo::SimilarityTransform placement = footprint.transform();
        for (double* scale : {&placement.scale.x(), &placement.scale.y()}) {
            if (!std::isfinite(*scale) || !(*scale > 0.0)) {
                *scale = 1.0;
            }
        }
        return placement;
    }

    /// Where `footprint` puts a child placed at `position`, its scale
    /// moving the child but neither turning nor stretching it.
    [[nodiscard]] inline geo::RigidTransform boardPlacement(const geo::RigidTransform& position, const geo::SimilarityTransform& footprint) {
        return {geo::transformPoint(footprint.matrix(), position.position), footprint.angle + position.angle};
    }

    /// `length` to the nearest nanometre.
    [[nodiscard]] inline double nanometres(double length) {
        return std::round(length * 1e6) / 1e6;
    }

    /// `text` as a scaled footprint draws it: its glyphs `scale.x()`
    /// times as wide and `scale.y()` times as tall, and an explicit pen
    /// the mean of the two times as wide, to the nanometre.  Without one
    /// (or with a zero one) its pen stays automatic, from the scaled
    /// width.
    [[nodiscard]] inline qicad::Text scaledText(qicad::Text text, const Vector2d& scale) {
        const std::optional<double> height = text.font.height ? text.font.height : text.font.width;
        const std::optional<double> width = text.font.width ? text.font.width : text.font.height;
        if (height) {
            text.font.height = *height * scale.y();
        }
        if (width) {
            text.font.width = *width * scale.x();
        }
        if (text.font.thickness && *text.font.thickness != 0.0) {
            text.font.thickness = nanometres(*text.font.thickness * (scale.x() + scale.y()) / 2.0);
        }
        return text;
    }

    /// How wide and high `pad`'s drill is, in its own axes, in a footprint scaled
    /// by `scale`: scaled as the pad is, an oval in the pad's axes and a disc by
    /// the mean scale.  Nothing at all if it has no drill.
    [[nodiscard]] inline Vector2d scaledDrillSize(const board::PadItem& pad, const Vector2d& scale) {
        if (!pad.drill) {
            return {};
        }
        Vector2d factors{1.0, 1.0};
        if (scale != Vector2d{1.0, 1.0}) {
            const double turn = pad.position().angle.radians();
            const double c = std::cos(turn) * std::cos(turn);
            const double s = std::sin(turn) * std::sin(turn);
            factors = pad.drill->oval ? Vector2d{scale.x() * c + scale.y() * s, scale.x() * s + scale.y() * c}
                                      : Vector2d{(scale.x() + scale.y()) / 2.0, (scale.x() + scale.y()) / 2.0};
        }
        return pad.drill->oval ? Vector2d{pad.drill->width.value_or(0.0) * factors.x(), pad.drill->height.value_or(0.0) * factors.y()}
                               : Vector2d{pad.drill->diameter.value_or(0.0) * factors.x(), pad.drill->diameter.value_or(0.0) * factors.y()};
    }

    /// A text box or table cell as a scaled footprint draws it on the
    /// board, its text scaled (see scaledText()) and its margins kept.
    /// A rectangular one stays a rectangle: its centre is moved, its
    /// extents in its own axes scaled by the footprint's x and y scales,
    /// and it is turned by both angles.  A frame of points has its
    /// points moved.
    template <class Box>
    [[nodiscard]] Box boxOnBoard(Box box, const geo::SimilarityTransform& footprint) {
        const Matrix3x3d matrix = footprint.matrix();
        box.text = scaledText(box.text, footprint.scale);
        if (box.points.empty()) {
            const geo::RigidTransform own = box.position();
            const Point2d start = own.position;
            const Vector2d diagonal = geo::transformDirection(own.inverseMatrix(), box.end.value_or(start) - start);
            const Vector2d half{diagonal.x() * footprint.scale.x() / 2.0, diagonal.y() * footprint.scale.y() / 2.0};
            const Point2d centre = geo::transformPoint(matrix, start + geo::transformDirection(own.matrix(), diagonal / 2.0));
            const geo::RigidTransform turned{Point2d{}, footprint.angle + own.angle};
            const Vector2d offset = geo::transformDirection(turned.matrix(), half);
            box.setPosition(geo::RigidTransform{centre - offset, turned.angle});
            if (box.end) {
                box.end = centre + offset;
            }
            return box;
        }
        for (auto& element : box.points) {
            if (auto* point = qicad::getIf<Point2d>(&element)) {
                *point = geo::transformPoint(matrix, *point);
            } else if (auto* arc = qicad::getIf<PathArc>(&element)) {
                *arc = PathArc{geo::transformPoint(matrix, arc->start), geo::transformPoint(matrix, arc->mid), geo::transformPoint(matrix, arc->end)};
            }
        }
        box.setPosition(boardPlacement(box.position(), footprint));
        return box;
    }

}  // namespace qicad::detail
