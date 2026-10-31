// Internal: the members a pad, and each layer of its padstack, shape
// themselves with, shared by hit testing and copper shapes.
#pragma once

#include <string_view>
#include <vector>

#include "Detail/SExpression.hpp"
#include "Detail/Unrecognized.hpp"
#include "KiCad/Board/PadItem.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Indirect.hpp"

namespace kicad::detail {

    /// The simple shape a custom pad's primitives are added to, from its
    /// `(options ... (anchor rect|circle))`.
    enum class PadAnchor {
        Rectangle,  ///< The rectangle of the pad's size.
        Circle,     ///< The circle whose diameter is the size's width.
    };

    /// The members a pad and each layer of its padstack shape themselves
    /// with.
    struct PadOutline {
        board::PadShape shape;
        Vector2d size;
        Point2d offset;
        double roundrectRratio;
        double chamferRatio;
        board::ChamferCorners chamfer;
        Vector2d rectangleDelta;
        PadAnchor anchor;
        const std::vector<board::PadPrimitive>* primitives;
    };

    /// Whether the `(options ...)` form kept in `extra` gives `name` the
    /// atom `value`, as `(anchor circle)` or `(clearance convexhull)`.
    inline bool padOption(const Extra& extra, std::string_view name, std::string_view value) {
        for (const auto& kept : extra) {
            const auto* form = kicad::getIf<Unrecognized>(&kept);
            if (!form || form->name() != "options" || !nodeOf(*form).isList()) {
                continue;
            }
            for (const auto& option : nodeOf(*form).list().args) {
                if (option.isList() && option.list().head == name && option.list().args.size() == 1 && option.list().args[0].isAtom() &&
                    option.list().args[0].atom().value == value) {
                    return true;
                }
            }
        }
        return false;
    }

    /// The anchor named by an `(options ...)` form kept in `extra`: a
    /// rectangle when there is none.
    inline PadAnchor padAnchor(const Extra& extra) {
        return padOption(extra, "anchor", "circle") ? PadAnchor::Circle : PadAnchor::Rectangle;
    }

    /// Whether the `(options ...)` form kept in `extra` takes a custom
    /// pad's zone clearance from its convex hull, `(clearance convexhull)`,
    /// rather than its outline.
    inline bool clearsByConvexHull(const Extra& extra) {
        return padOption(extra, "clearance", "convexhull");
    }

    /// The outline a pad shapes itself with.  The drill's historical
    /// offset moves this land, not the hole.
    inline PadOutline padOutline(const board::PadItem& pad) {
        return {
            pad.shape,
            pad.size.value_or(Vector2d{}),
            pad.drill ? pad.drill->offset.value_or(Point2d{}) : Point2d{},
            pad.roundrectRratio.value_or(0.0),
            pad.chamferRatio.value_or(0.0),
            pad.chamfer.value_or(board::ChamferCorners{}),
            pad.rectangleDelta.value_or(Vector2d{}),
            padAnchor(pad.extra),
            &pad.primitives};
    }

    /// The outline a padstack layer shapes itself with, taking each member
    /// it leaves out from the pad's own outline `own`.  Its anchor is its
    /// own: a custom layer without options anchors on a rectangle.
    inline PadOutline layerOutline(const board::PadstackLayer& layer, const PadOutline& own) {
        return {
            layer.shape.value_or(own.shape),
            layer.size.value_or(own.size),
            layer.offset.value_or(Point2d{}),
            layer.roundrectRratio.value_or(own.roundrectRratio),
            layer.chamferRatio.value_or(own.chamferRatio),
            layer.chamfer.value_or(own.chamfer),
            layer.rectangleDelta.value_or(own.rectangleDelta),
            padAnchor(layer.extra),
            &layer.primitives};
    }

}  // namespace kicad::detail
