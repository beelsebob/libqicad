// Internal: text set inside a frame, as text boxes and table cells set it.
#pragma once

#include <optional>

#include "KiCad/Drawing.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"

namespace kicad::detail {

    /// Text and the placement that sets its own frame on the document.
    struct FramedText {
        kicad::Text text;
        geo::RigidTransform placement;
    };

    /// `text` set inside `frame`, a box in the axes of `placement`: inset by
    /// `margins` and placed at the inset frame's edge or middle that its
    /// justification names, turned with the frame (see Bounds.cpp).
    [[nodiscard]] FramedText framedText(const kicad::Text& text, const geo::Box2d& frame, const geo::RigidTransform& placement,
                                        const std::optional<Margins>& margins);

}  // namespace kicad::detail
